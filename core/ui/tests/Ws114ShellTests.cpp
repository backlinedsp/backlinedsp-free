// WS-114 (b): teclas 1 a 6 y Ctrl/Cmd+, por AppShell::keyPressed, Ajustes con la franja de modos a la vista y la
// preferencia «Barra de modos compacta» en Ajustes › Apariencia. Las pulsaciones se construyen con juce::KeyPress en
// código y pasan por AppShell::keyPressed: nunca se envía entrada al sistema y no hay ventanas. Nombres de TEST_CASE
// sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/LayoutMetrics.h"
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

struct Shell
{
    explicit Shell(Density density = Density::Normal)
    {
        std::string error;
        REQUIRE(
            MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, EditionLimits::unlimited(), mock, error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        shell = std::make_unique<AppShell>(*mock, o);
        shell->setSize(1366, 768);
        shell->setTextFocusProbe([] { return false; });
        shell->onAppearanceChanged = [this](Appearance a) { chosen.push_back(a); };
        shell->refresh(0);
    }
    bool press(Key k, bool primary = false)
    {
        return shell->keyPressed(keyPressFromChord(KeyChord{k, primary, false, false}));
    }
    bool digit(int n)
    {
        return press(digitKey(n));
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    RackView& rack()
    {
        return shell->rack();
    }
    std::unique_ptr<MockEngine> mock;
    std::unique_ptr<AppShell> shell;
    std::vector<Appearance> chosen;
    juce::uint32 now = 0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws114 shell: keys 1 to 5 go to the modes in the order of the strip",
                 "[ws114][shell][keys]")
{
    Shell s;
    CHECK(s.digit(2));
    CHECK(s.rack().currentMode() == Mode::Chain);
    CHECK(s.digit(3));
    CHECK(s.rack().currentMode() == Mode::Cues);
    CHECK(s.rack().snapshotsVisible());
    CHECK_FALSE(s.digit(6)); // WS-227: la 6 ya no hace nada y el modo no cambia
    CHECK(s.rack().currentMode() == Mode::Cues);
    CHECK(s.digit(2));
    CHECK(s.digit(1));
    CHECK(s.rack().currentMode() == Mode::Rack);
    CHECK_FALSE(s.rack().chainVisible());
    // La 4 es Canales (WS-114 c): abre su vista desde cualquier modo
    CHECK(s.digit(3));
    CHECK(s.digit(4));
    CHECK(s.rack().currentMode() == Mode::Channels);
    CHECK(s.rack().channelsVisible());
    CHECK_FALSE(s.rack().snapshotsVisible());
    // La 5 es Mapping (WS-114 d): abre la tabla y la misma tecla desde otro modo vuelve a ella
    CHECK(s.digit(5));
    CHECK(s.rack().currentMode() == Mode::Mapping);
    CHECK(s.rack().mappingVisible());
    CHECK_FALSE(s.rack().snapshotsVisible());
    // La 6 (antes Directo), la 7 y la 9 no son de nadie
    CHECK_FALSE(s.digit(6));
    CHECK(s.rack().currentMode() == Mode::Mapping);
    CHECK_FALSE(s.digit(7));
    CHECK_FALSE(s.digit(9));
    // Las teclas de modo, como las demas, no envian nada al motor: el estado de SHOW y el pánico no cambian
    CHECK_FALSE(s.mock->state().showMode);
    CHECK_FALSE(s.mock->state().panic.on);
}

TEST_CASE_METHOD(JuceFixture, "ws114 shell: with a text field focused the digits are the field's",
                 "[ws114][shell][keys]")
{
    Shell s;
    bool focus = true;
    s.shell->setTextFocusProbe([&] { return focus; });
    for (int n = 1; n <= 6; ++n)
        CHECK_FALSE(s.digit(n));
    CHECK(s.rack().currentMode() == Mode::Rack);
    focus = false;
    CHECK(s.digit(3));
    CHECK(s.rack().currentMode() == Mode::Cues);
}

TEST_CASE_METHOD(JuceFixture, "ws114 shell: a snapshot keyTrigger wins over the mode key", "[ws114][shell][keys]")
{
    Shell s;
    REQUIRE(s.mock->state().snapshots.size() >= 3);
    const auto target = s.mock->state().snapshots[2].id;
    REQUIRE(s.mock->setSnapshotKeyTrigger(target, "3") == CommandResult::Ok);
    s.tick();
    CHECK(s.digit(3)); // recall del snapshot, no el modo Cues
    CHECK(s.mock->state().activeSnapshotIndex == 2);
    CHECK(s.rack().currentMode() == Mode::Rack);
    CHECK_FALSE(s.rack().snapshotsVisible());
    // Las demas teclas de modo siguen valiendo
    CHECK(s.digit(2));
    CHECK(s.rack().currentMode() == Mode::Chain);
    // Con SHOW, igual
    REQUIRE(s.mock->setShowMode(true) == CommandResult::Ok);
    s.tick();
    CHECK(s.digit(1));
    CHECK(s.digit(3));
    CHECK(s.rack().currentMode() == Mode::Rack);
}

TEST_CASE_METHOD(JuceFixture, "ws114 shell: with SHOW all the available modes open by key, palette and strip",
                 "[ws114][shell][show]")
{
    Shell s;
    REQUIRE(s.mock->setShowMode(true) == CommandResult::Ok);
    s.tick();
    CHECK(s.digit(2));
    CHECK(s.rack().chainVisible()); // la Cadena, en sólo lectura
    CHECK(s.digit(3));
    CHECK(s.rack().snapshotsVisible());
    CHECK(s.digit(5));
    CHECK(s.rack().mappingVisible()); // Mapping, en sólo lectura
    CHECK(s.digit(1));
    CHECK(s.rack().currentMode() == Mode::Rack);
    s.rack().modeBar().modeButton(Mode::Chain).onClick();
    CHECK(s.rack().chainVisible());
    s.shell->openPalette();
    s.shell->palette().setQuery("cadena");
    REQUIRE_FALSE(s.shell->palette().results().empty());
    CHECK(s.shell->palette().activate(0));
    CHECK(s.rack().currentMode() == Mode::Chain);
    // El contenido sigue bloqueado por el motor
    CHECK(s.mock->removePlugin(PluginId{3}) == CommandResult::Locked);
    // SHOW y pánico a la vista en todo momento
    CHECK(s.rack().topBar().isVisible());
    CHECK(s.rack().topBar().showSwitch().isVisible());
    CHECK(s.rack().topBar().panicButton().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114 shell: Ctrl comma opens Settings, which leaves the top bar and the strip in view",
                 "[ws114][shell][settings]")
{
    Shell s;
    CHECK_FALSE(s.shell->settingsVisible());
    CHECK(s.press(Key::Comma, true));
    REQUIRE(s.shell->settingsVisible());
    auto& bar = s.rack().modeBar();
    CHECK(bar.settingsButton().isToggled());
    CHECK(s.shell->settings().getY() >= bar.getBottom());
    CHECK(s.shell->settings().getBottom() == s.shell->getHeight());
    CHECK(s.rack().topBar().getBottom() <= bar.getY());
    CHECK(s.rack().nav().layer == Layer::Settings);
    // El icono de Ajustes con la pantalla abierta la cierra
    bar.settingsButton().onClick();
    CHECK_FALSE(s.shell->settingsVisible());
    CHECK_FALSE(bar.settingsButton().isToggled());
    CHECK(s.rack().nav().layer == Layer::None);
    // Elegir un modo con Ajustes abierta la cierra y va al modo
    s.shell->openSettings();
    REQUIRE(s.shell->settingsVisible());
    bar.modeButton(Mode::Cues).onClick();
    CHECK_FALSE(s.shell->settingsVisible());
    CHECK(s.rack().currentMode() == Mode::Cues);
    CHECK_FALSE(bar.settingsButton().isToggled());
    // Esc la cierra como siempre
    s.shell->openSettings();
    CHECK(s.shell->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.shell->settingsVisible());
    CHECK_FALSE(bar.settingsButton().isToggled());
    // Ajustes tambien se abre con SHOW (en sólo lectura)
    REQUIRE(s.mock->setShowMode(true) == CommandResult::Ok);
    s.tick();
    CHECK(s.press(Key::Comma, true));
    CHECK(s.shell->settingsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114 shell: the compact strip preference applies live and keeps the other options",
                 "[ws114][shell][settings][compact]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Shell s(density);
        s.shell->setSize(1920, 900);
        s.tick();
        s.shell->openSettings(SettingsSection::Appearance);
        s.tick();
        auto& settings = s.shell->settings();
        REQUIRE(settings.compactModeBarButton(true) != nullptr);
        REQUIRE(settings.compactModeBarButton(false) != nullptr);
        CHECK(settings.compactModeBarButton(false)->isSelected()); // apagada por defecto
        CHECK_FALSE(settings.compactModeBarButton(true)->isSelected());
        CHECK(settings.compactModeBarButton(true)->getHeight() >= minTouchTarget(density));
        CHECK(s.rack().modeBar().modesLabelled());
        const auto height = s.rack().modeBar().getHeight();

        settings.reduceMotionButton(true)->onClick(); // otra opcion previa
        s.tick();
        settings.compactModeBarButton(true)->onClick();
        CHECK(s.rack().compactModeBar()); // en caliente, sin reiniciar
        CHECK_FALSE(s.rack().modeBar().modesLabelled());
        CHECK(s.rack().modeBar().getHeight() == height); // mismo alto
        REQUIRE_FALSE(s.chosen.empty());
        CHECK(s.chosen.back().compactModeBar);
        CHECK(s.chosen.back().reduceMotion); // conserva lo demas
        CHECK(s.shell->appearance().compactModeBar);
        s.tick();
        CHECK(settings.compactModeBarButton(true)->isSelected());

        // Cambiar otra opcion conserva la preferencia
        settings.densityButton(density)->onClick();
        CHECK(s.chosen.back().compactModeBar);
        CHECK(s.rack().compactModeBar());
        settings.thumbnailsButton(false)->onClick();
        CHECK(s.chosen.back().compactModeBar);

        s.tick();
        settings.compactModeBarButton(false)->onClick();
        CHECK_FALSE(s.rack().compactModeBar());
        CHECK(s.rack().modeBar().modesLabelled());
        CHECK_FALSE(s.chosen.back().compactModeBar);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws114 shell: the compact strip preference is read-only with SHOW",
                 "[ws114][shell][settings][show]")
{
    Shell s;
    REQUIRE(s.mock->setShowMode(true) == CommandResult::Ok);
    s.tick();
    s.shell->openSettings(SettingsSection::Appearance);
    s.tick();
    const auto before = s.chosen.size();
    s.shell->settings().compactModeBarButton(true)->onClick();
    CHECK(s.chosen.size() == before);
    CHECK_FALSE(s.rack().compactModeBar());
}

// ---- CA-b7: capas de la ventana sobre el panel de plugin
// --------------------------------------------------------------

namespace
{
using Kind = MockEngine::EditorCall::Kind;

int countCalls(const MockEngine& mock, Kind kind)
{
    int n = 0;
    for (const auto& c : mock.editorCalls())
        n += c.kind == kind ? 1 : 0;
    return n;
}

struct PanelShell : Shell
{
    explicit PanelShell(Density density = Density::Normal) : Shell(density)
    {
        mock->setHasEditor(PluginId{3}, true);
        rack().floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack().floatingEditors().setDisplayOverride(0);
        REQUIRE(rack().runAction("plugin:pl3") == "ok");
        REQUIRE(rack().pluginScreenVisible());
        REQUIRE(mock->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
        tick();
    }
    bool editorVisible() const
    {
        return mock->pluginDetail(PluginId{3}).editor == EditorStatus::Visible;
    }
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws114 shell: Settings over the panel hides the editor, keeps it hidden through a density change and "
                 "reopens it in the new gap",
                 "[ws114][shell][cab7]")
{
    PanelShell s;
    const int shows = countCalls(*s.mock, Kind::Show);
    const int closes = countCalls(*s.mock, Kind::Close);
    const auto gapBefore = s.rack().pluginScreen()->editorPlacement();

    CHECK(s.press(Key::Comma, true)); // Ctrl+, abre Ajustes
    REQUIRE(s.shell->settingsVisible());
    CHECK_FALSE(s.editorVisible()); // editor.hide antes de dibujar Ajustes
    CHECK(s.rack().pluginScreen()->hiddenByCover());

    s.shell->openSettings(SettingsSection::Appearance);
    s.tick();
    s.shell->settings().densityButton(Density::Touch)->onClick();
    s.tick();
    CHECK_FALSE(s.editorVisible()); // sigue oculto mientras Ajustes esté abierto
    CHECK(countCalls(*s.mock, Kind::Show) == shows);
    CHECK(s.shell->settingsVisible());

    s.shell->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)); // salir de Ajustes
    REQUIRE_FALSE(s.shell->settingsVisible());
    CHECK(s.editorVisible());
    CHECK(countCalls(*s.mock, Kind::Show) == shows + 1);
    CHECK(countCalls(*s.mock, Kind::Close) == closes); // nunca editor.close
    const auto& last = s.mock->editorCalls().back();
    REQUIRE(last.kind == Kind::Show);
    REQUIRE(last.withPlacement);
    const auto gap = s.rack().pluginScreen()->editorPlacement();
    CHECK(last.placement.x == gap.x);
    CHECK(last.placement.y == gap.y);
    CHECK(last.placement.width == gap.width);
    CHECK(last.placement.height == gap.height);
    CHECK((gap.width != gapBefore.width || gap.height != gapBefore.height || gap.y != gapBefore.y)); // hueco nuevo
    CHECK(s.shell->appearance().density == Density::Touch);
    // El panel sigue donde estaba, sobre su modo de origen
    CHECK(s.rack().pluginScreenVisible());
    CHECK(s.rack().nav().layer == Layer::Plugin);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws114 shell: the palette, the pairing panel and the close dialog hide the editor while open",
                 "[ws114][shell][cab7]")
{
    PanelShell s;
    // Paleta
    s.shell->openPalette();
    CHECK_FALSE(s.editorVisible());
    s.shell->closePalette();
    CHECK(s.editorVisible());
    // Emparejar una tablet
    s.shell->openPairing();
    if (s.shell->pairingVisible())
    {
        CHECK_FALSE(s.editorVisible());
        s.shell->closePairing();
        CHECK(s.editorVisible());
    }
    // Dialogo de cierre
    s.shell->showCloseView(describeClose({true, ConnectionStatus::Connected, true, false, false, "Sesion"}));
    CHECK_FALSE(s.editorVisible());
    s.shell->hideClosePanel();
    CHECK(s.editorVisible());
    CHECK(countCalls(*s.mock, Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws114 shell: Settings over a mode without panel sends no editor commands",
                 "[ws114][shell][cab7]")
{
    Shell s;
    s.mock->setHasEditor(PluginId{3}, true);
    const auto before = s.mock->editorCalls().size();
    s.shell->openSettings();
    s.shell->closeSettings();
    s.shell->openPalette();
    s.shell->closePalette();
    CHECK(s.mock->editorCalls().size() == before);
}
