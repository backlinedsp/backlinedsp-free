// WS-124: auditoria de las capas que se dibujan con el editor nativo abierto. Cada fila de la matriz
// (core/ui/include/backlinedsp/ui/rack/EditorLayers.h) tiene aqui su
// prueba: la app COMPLETA (AppShell) sobre MockEngine, que registra las ordenes editor.* tal como las veria el motor.
// Sin ventanas ni entrada del sistema: las capas se abren por la API publica (la misma que usan los toques y las
// teclas) y el hueco se compara con la ultima orden `editor.show`. Nombres de TEST_CASE solo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/rack/EditorLayers.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <functional>
#include <set>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

using Kind = MockEngine::EditorCall::Kind;

struct LayerRig
{
    explicit LayerRig(Density density = Density::Normal)
    {
        std::string error;
        REQUIRE(
            MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, EditionLimits::unlimited(), mock, error));
        mock->setHasEditor(PluginId{3}, true);
        mock->setHasEditor(PluginId{4}, true);
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        shell = std::make_unique<AppShell>(*mock, o);
        shell->setSize(1366, 768);
        shell->setTextFocusProbe([] { return false; });
        shell->setInputsProvider([this] { return inputs; });
        shell->rack().setPluginLibrary(mock.get());
        shell->rack().floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        shell->rack().floatingEditors().setDisplayOverride(0);
        tick();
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
    /// Ordenes que traen el editor de vuelta a la vista: `editor.show` o `editor.open` de una ventana ya creada.
    int comebacks() const
    {
        return count(Kind::Show) + count(Kind::Open);
    }
    int count(Kind kind) const
    {
        int n = 0;
        for (const auto& c : mock->editorCalls())
            n += c.kind == kind ? 1 : 0;
        return n;
    }
    /// Abre el panel del plugin 3 con su editor visible en el hueco.
    void openPanel()
    {
        REQUIRE(rack().runAction("plugin:pl3") == "ok");
        REQUIRE(rack().pluginScreenVisible());
        REQUIRE(editor() == EditorStatus::Visible);
    }
    EditorStatus editor(std::uint32_t plugin = 3) const
    {
        return mock->pluginDetail(PluginId{plugin}).editor;
    }
    EditorPlacement gap()
    {
        return rack().pluginScreen()->editorPlacement();
    }
    static bool sameGap(const EditorPlacement& a, const EditorPlacement& b)
    {
        return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
    }
    std::unique_ptr<MockEngine> mock;
    std::unique_ptr<AppShell> shell;
    ShellInputs inputs{ConnectionStatus::Connected, true, {}};
    juce::uint32 now = 0;
};

struct Layer
{
    const char* id;
    std::function<void(LayerRig&)> open;
    std::function<void(LayerRig&)> close;
};

std::vector<Layer> coveringLayers()
{
    return {
        {"settings", [](LayerRig& r) { r.shell->openSettings(SettingsSection::Appearance); },
         [](LayerRig& r) { r.shell->closeSettings(); }},
        {"palette", [](LayerRig& r) { r.shell->openPalette(); }, [](LayerRig& r) { r.shell->closePalette(); }},
        {"pairing", [](LayerRig& r) { r.shell->openPairing(); }, [](LayerRig& r) { r.shell->closePairing(); }},
        {"toast",
         [](LayerRig& r)
         {
             r.shell->postAlert("a", "Un aviso");
             r.shell->openAlertList();
         },
         [](LayerRig& r) { r.shell->closeAlertList(); }}, // WS-253 (a): la lista de avisos
        {"close-dialog", [](LayerRig& r)
         { r.shell->showCloseView(describeClose({true, ConnectionStatus::Connected, true, false, true, "Show"})); },
         [](LayerRig& r) { r.shell->hideClosePanel(); }},
    };
}
} // namespace

// ---- Capas que tapan el hueco: editor.hide al abrir, editor.show con el hueco recalculado al cerrar
// -------------------

TEST_CASE_METHOD(JuceFixture, "ws124 layers: each covering layer hides the docked editor and restores it in the gap",
                 "[ws124][layers][cover]")
{
    for (const auto& layer : coveringLayers())
    {
        INFO("capa: " << layer.id);
        LayerRig r;
        r.openPanel();
        const int hides = r.count(Kind::Hide);
        const int shows = r.count(Kind::Show);
        layer.open(r);
        r.tick();
        CHECK(r.rack().pluginScreen()->hiddenByCover());
        CHECK(r.editor() == EditorStatus::Hidden);
        CHECK(r.count(Kind::Hide) == hides + 1);
        CHECK(r.count(Kind::Close) == 0); // editor.hide, nunca editor.close
        layer.close(r);
        r.tick();
        CHECK_FALSE(r.rack().pluginScreen()->hiddenByCover());
        CHECK(r.editor() == EditorStatus::Visible);
        CHECK(r.count(Kind::Show) == shows + 1);
        CHECK(r.count(Kind::Close) == 0);
        const auto& last = r.mock->editorCalls().back();
        REQUIRE(last.kind == Kind::Show);
        CHECK(last.withPlacement);
        CHECK(LayerRig::sameGap(last.placement, r.gap())); // en el hueco de ahora
        CHECK_FALSE(last.placement.fullscreen);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: every covering layer has a matrix row and the audit lists them all",
                 "[ws124][layers][cover]")
{
    std::set<std::string> rows;
    for (const auto& row : editorLayerRows())
        rows.insert(row.id);
    for (const auto& layer : coveringLayers())
        CHECK(rows.count(layer.id) == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: two layers at once keep the editor hidden until the last one closes",
                 "[ws124][layers][cover][stack]")
{
    LayerRig r;
    r.openPanel();
    r.shell->openSettings(SettingsSection::Appearance);
    r.tick();
    REQUIRE(r.editor() == EditorStatus::Hidden);
    const int shows = r.count(Kind::Show);
    // El dialogo de cierre sobre Ajustes (el usuario pulsa cerrar la ventana con Ajustes abierta)
    r.shell->showCloseView(describeClose({true, ConnectionStatus::Connected, true, false, true, "Show"}));
    r.tick();
    CHECK(r.editor() == EditorStatus::Hidden);
    r.shell->hideClosePanel();
    r.tick();
    CHECK(r.editor() == EditorStatus::Hidden); // Ajustes sigue abierta
    CHECK(r.count(Kind::Show) == shows);
    r.shell->closeSettings();
    r.tick();
    CHECK(r.editor() == EditorStatus::Visible);
    CHECK(r.count(Kind::Show) == shows + 1);
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws124 layers: density, text size and theme change under Settings and the editor returns in the new gap",
    "[ws124][layers][appearance]")
{
    LayerRig r;
    r.openPanel();
    const auto before = r.gap();
    const int shows = r.count(Kind::Show);
    r.shell->openSettings(SettingsSection::Appearance);
    r.tick();
    REQUIRE(r.editor() == EditorStatus::Hidden);
    auto a = r.shell->appearance();
    a.density = Density::Touch;
    r.shell->applyAppearance(a);
    r.tick();
    CHECK(r.editor() == EditorStatus::Hidden); // sigue oculto con Ajustes abierta
    a.textScale = TextScale::Large;
    r.shell->applyAppearance(a);
    r.tick();
    a.theme = ThemeMode::Light;
    r.shell->applyAppearance(a);
    r.tick();
    CHECK(r.editor() == EditorStatus::Hidden);
    CHECK(r.count(Kind::Show) == shows); // nada se mando mientras tanto
    r.shell->closeSettings();
    r.tick();
    REQUIRE(r.editor() == EditorStatus::Visible);
    const auto after = r.gap();
    CHECK_FALSE(LayerRig::sameGap(before, after));
    const auto& last = r.mock->editorCalls().back();
    REQUIRE(last.kind == Kind::Show);
    CHECK(LayerRig::sameGap(last.placement, after)); // el hueco NUEVO, no el viejo
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: a density change without a layer repositions the editor (follow)",
                 "[ws124][layers][appearance][follow]")
{
    LayerRig r;
    r.openPanel();
    const auto before = r.gap();
    auto a = r.shell->appearance();
    a.density = Density::Touch;
    r.shell->applyAppearance(a); // por ejemplo, la preferencia llega de fuera con el panel a la vista
    r.tick();
    auto* screen = r.rack().pluginScreen();
    screen->flushFollow();
    const auto after = r.gap();
    CHECK_FALSE(LayerRig::sameGap(before, after));
    CHECK(r.editor() == EditorStatus::Visible);
    const auto& last = r.mock->editorCalls().back();
    REQUIRE(last.kind == Kind::Show);
    CHECK(LayerRig::sameGap(last.placement, after));
    CHECK(r.count(Kind::Close) == 0);
}

// ---- Cambios de modo y capas internas del panel
// ------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws124 layers: changing mode with the panel open hides the editor and never closes it",
                 "[ws124][layers][mode]")
{
    for (const auto mode : {Mode::Rack, Mode::Chain, Mode::Cues, Mode::Channels})
    {
        LayerRig r;
        r.openPanel();
        const int hides = r.count(Kind::Hide);
        r.rack().modeBar().modeButton(mode).onClick();
        r.tick();
        CHECK_FALSE(r.rack().pluginScreenVisible());
        CHECK(r.editor() == EditorStatus::Hidden);
        CHECK(r.count(Kind::Hide) == hides + 1);
        CHECK(r.count(Kind::Close) == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: the library drawer over the panel hides the editor and never closes it",
                 "[ws124][layers][drawer]")
{
    LayerRig r;
    r.openPanel();
    const int hides = r.count(Kind::Hide);
    r.rack().modeBar().libraryButton().onClick();
    r.tick();
    CHECK(r.rack().pluginsVisible());
    CHECK(r.editor() == EditorStatus::Hidden);
    CHECK(r.count(Kind::Hide) == hides + 1);
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: the Parameters sheet hides the editor and closing it restores it",
                 "[ws124][layers][params]")
{
    LayerRig r;
    r.openPanel();
    auto* screen = r.rack().pluginScreen();
    const int hides = r.count(Kind::Hide);
    const int back = r.comebacks();
    screen->openParamsSheet();
    CHECK(r.editor() == EditorStatus::Hidden);
    CHECK(r.count(Kind::Hide) == hides + 1);
    screen->closeParamsSheet();
    CHECK(r.editor() == EditorStatus::Visible);
    CHECK(r.comebacks() == back + 1);
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: Settings over the Parameters sheet never brings the editor back early",
                 "[ws124][layers][params][stack]")
{
    LayerRig r;
    r.openPanel();
    auto* screen = r.rack().pluginScreen();
    screen->openParamsSheet();
    REQUIRE(r.editor() == EditorStatus::Hidden);
    const int shows = r.count(Kind::Show);
    r.shell->openSettings(SettingsSection::Appearance);
    r.tick();
    r.shell->closeSettings();
    r.tick();
    CHECK(r.editor() == EditorStatus::Hidden); // la hoja sigue abierta: el editor no vuelve debajo de ella
    CHECK(r.count(Kind::Show) == shows);
    screen->closeParamsSheet();
    CHECK(r.editor() == EditorStatus::Visible);
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: switching slot hides the previous editor and never closes it",
                 "[ws124][layers][tabs]")
{
    LayerRig r;
    r.openPanel();
    auto* screen = r.rack().pluginScreen();
    const int hides = r.count(Kind::Hide);
    REQUIRE(screen->switchToPlugin(PluginId{4}));
    CHECK(r.editor(3) == EditorStatus::Hidden);
    CHECK(r.count(Kind::Hide) >= hides + 1);
    CHECK(r.count(Kind::Close) == 0);
}

// ---- Capas que no pueden abrirse con el panel abierto
// -------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws124 layers: with the panel open the strips are not reachable, so no channel menu or drop panel",
                 "[ws124][layers][unreachable]")
{
    LayerRig r;
    r.openPanel();
    CHECK_FALSE(r.rack().rackVisible()); // las tiras del Rack no estan a la vista: sin menu de canal ni panel de soltar
    CHECK_FALSE(r.rack().channelMenuOpen());
    CHECK_FALSE(r.rack().dropPanelOpen());
}

// ---- Cambios de ventana: minimizar, pantalla completa, otra pantalla, franja de aviso del motor
// -----------------------------

TEST_CASE_METHOD(JuceFixture, "ws124 layers: minimising the app hides the editor and restoring it shows it in the gap",
                 "[ws124][layers][window]")
{
    LayerRig r;
    r.openPanel();
    auto* screen = r.rack().pluginScreen();
    const int hides = r.count(Kind::Hide);
    const int shows = r.count(Kind::Show);
    screen->windowMinimised(true); // sin duena (motor remoto o sin soporte): editor.hide
    CHECK(r.editor() == EditorStatus::Hidden);
    CHECK(r.count(Kind::Hide) == hides + 1);
    screen->windowMinimised(false);
    CHECK(r.editor() == EditorStatus::Visible);
    CHECK(r.count(Kind::Show) == shows + 1);
    CHECK(r.count(Kind::Close) == 0);
    const auto& last = r.mock->editorCalls().back();
    CHECK(last.withPlacement);
    CHECK(LayerRig::sameGap(last.placement, r.gap()));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws124 layers: a layer open while the app is minimised does not bring the editor back early",
                 "[ws124][layers][window][stack]")
{
    LayerRig r;
    r.openPanel();
    auto* screen = r.rack().pluginScreen();
    r.shell->openSettings(SettingsSection::Appearance);
    r.tick();
    REQUIRE(r.editor() == EditorStatus::Hidden);
    const int shows = r.count(Kind::Show);
    screen->windowMinimised(true);
    screen->windowMinimised(false); // restaurar con Ajustes abierta
    CHECK(r.editor() == EditorStatus::Hidden);
    CHECK(r.count(Kind::Show) == shows);
    r.shell->closeSettings();
    r.tick();
    CHECK(r.editor() == EditorStatus::Visible);
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: full screen and another display recolocate the editor without hiding it",
                 "[ws124][layers][window][follow]")
{
    LayerRig r;
    r.openPanel();
    auto* screen = r.rack().pluginScreen();
    const auto before = r.gap();
    const int hides = r.count(Kind::Hide);
    r.shell->setSize(1920, 1040); // pantalla completa de la app
    r.tick();
    screen->flushFollow();
    const auto full = r.gap();
    CHECK_FALSE(LayerRig::sameGap(before, full));
    CHECK(LayerRig::sameGap(r.mock->editorCalls().back().placement, full));
    screen->setDisplayOverride(1); // la ventana pasa a la segunda pantalla
    r.shell->setSize(1600, 900);
    r.tick();
    screen->flushFollow();
    const auto& last = r.mock->editorCalls().back();
    REQUIRE(last.kind == Kind::Show);
    CHECK(last.placement.display == 1);
    CHECK(LayerRig::sameGap(last.placement, r.gap()));
    CHECK(r.editor() == EditorStatus::Visible);
    CHECK(r.count(Kind::Hide) == hides); // nunca se oculta por moverse
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: the engine banner moves the gap and the editor follows it",
                 "[ws124][layers][banner][follow]")
{
    LayerRig r;
    r.openPanel();
    auto* screen = r.rack().pluginScreen();
    const auto before = r.gap();
    r.inputs = {ConnectionStatus::Reconnecting, true, {}}; // franja «Reconectando, el audio sigue»
    r.tick();
    REQUIRE(r.shell->bannerVisible());
    screen->flushFollow();
    const auto after = r.gap();
    CHECK(after.y > before.y); // la franja empuja el Rack hacia abajo
    CHECK(LayerRig::sameGap(r.mock->editorCalls().back().placement, after));
    CHECK(r.editor() == EditorStatus::Visible);
    r.inputs = {ConnectionStatus::Connected, true, {}};
    r.tick();
    screen->flushFollow();
    CHECK(LayerRig::sameGap(r.gap(), before)); // y vuelve cuando desaparece
    CHECK(LayerRig::sameGap(r.mock->editorCalls().back().placement, before));
    CHECK(r.count(Kind::Close) == 0);
}

// ---- Dialogos nativos del sistema
// ---------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws124 layers: a native save dialog draws nothing in the app so the editor stays untouched",
                 "[ws124][layers][native]")
{
    LayerRig r;
    r.openPanel();
    std::string suggested;
    r.shell->onChooseSavePath = [&](const std::string& path, std::function<void(const std::string&)>)
    { suggested = path; }; // el dialogo es del SO: la app no dibuja nada y el usuario aun no eligio
    const int hides = r.count(Kind::Hide);
    r.shell->exportDiagnosticsAs();
    r.tick();
    CHECK(r.editor() == EditorStatus::Visible);
    CHECK(r.count(Kind::Hide) == hides);
    CHECK(r.count(Kind::Close) == 0);
    CHECK_FALSE(r.rack().pluginScreen()->hiddenByCover());
}

// ---- Avisos y ventanas flotantes (hallazgos de WS-124, corregidos en WS-128)
// -------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws124 layers: the reason line and the alerts indicator stay out of the editor gap",
                 "[ws124][layers][notices]")
{
    // WS-253 (a): ya no hay avisos flotantes que apartar. La línea de motivo vive en la franja de modos y el indicador
    // «Avisos» en la barra superior: las dos están por encima del hueco del editor, con el editor a la vista.
    LayerRig r;
    r.openPanel();
    r.rack().showReason("Aviso de prueba");
    r.shell->postAlert("a", "Un suceso", "Hacer algo");
    r.rack().resized();
    r.tick();
    REQUIRE(r.rack().reasonLine().active());
    const auto gap = r.gap();
    const juce::Rectangle<int> hueco(gap.x, gap.y, gap.width, gap.height);
    const auto line = r.rack().modeBar().localAreaToGlobal(r.rack().modeBar().reasonArea());
    const auto indicator = r.rack().topBar().indicator().getScreenBounds();
    INFO("linea " << line.toString() << ", indicador " << indicator.toString() << ", hueco " << hueco.toString());
    REQUIRE_FALSE(line.isEmpty());
    CHECK_FALSE(line.intersects(hueco));
    CHECK_FALSE(indicator.intersects(hueco));
    CHECK(r.editor() == EditorStatus::Visible);
    CHECK_FALSE(r.shell->alertListOpen()); // y la lista no se abre sola: el editor sigue a la vista
}

TEST_CASE_METHOD(JuceFixture,
                 "ws124 layers: the alerts list is a layer that hides the docked editor and restores it when it closes",
                 "[ws124][layers][toast]")
{
    LayerRig r;
    r.openPanel();
    r.shell->postAlert("informe", "Informe guardado en C:/x/informe.md", "Abrir carpeta");
    r.tick();
    CHECK(r.editor() == EditorStatus::Visible); // la entrada nueva no toca el editor
    const int hides = r.count(Kind::Hide);
    const int shows = r.count(Kind::Show);
    r.shell->openAlertList();
    r.tick();
    CHECK(r.rack().pluginScreen()->hiddenByCover());
    CHECK(r.editor() == EditorStatus::Hidden);
    CHECK(r.count(Kind::Hide) == hides + 1);
    CHECK(r.count(Kind::Close) == 0); // editor.hide, nunca editor.close
    // El botón de la fila sigue siendo un objetivo táctil con la lista sobre el editor.
    REQUIRE(r.shell->alertsList().actionButton(0) != nullptr);
    CHECK(r.shell->alertsList().actionButton(0)->getHeight() >= 44);
    r.shell->closeAlertList();
    r.tick();
    CHECK_FALSE(r.rack().pluginScreen()->hiddenByCover());
    CHECK(r.editor() == EditorStatus::Visible);
    CHECK(r.count(Kind::Show) == shows + 1);
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws124 layers: a layer over a floating window hides it and restores it",
                 "[ws124][layers][floating]")
{
    LayerRig r;
    r.mock->setEditorNaturalSize(PluginId{4}, 480, 352, true, false); // el motor real publica el tamaño de la ventana
    REQUIRE(r.rack().floatingEditors().open(PluginId{4}, false) == FloatingEditors::OpenResult::Opened);
    REQUIRE(r.editor(4) == EditorStatus::Visible);
    r.mock->simulateEditorMoved(PluginId{4}, 300, 200); // dentro de la ventana de la app, bajo la capa
    r.rack().floatingEditors().refresh(true);
    const int hides = r.count(Kind::Hide);
    r.shell->openPalette();
    r.tick();
    CHECK(r.shell->paletteVisible());
    CHECK(r.editor(4) == EditorStatus::Hidden); // WS-128: ya no queda la capa debajo
    CHECK(r.count(Kind::Hide) == hides + 1);
    r.shell->closePalette();
    r.tick();
    CHECK(r.editor(4) == EditorStatus::Visible);
    CHECK(r.count(Kind::Close) == 0);
}
