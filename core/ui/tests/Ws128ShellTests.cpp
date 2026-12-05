// WS-128: ninguna capa de la app queda debajo de un editor nativo. La app COMPLETA (AppShell) sobre MockEngine, que
// registra las ordenes editor.* tal como las veria el motor: una capa que cubre oculta las flotantes cuya ventana la
// solapa (editor.hide, nunca close) y las restaura al cerrarse; las que no solapan no cambian; con ventana owned la
// regla vale igual; y con un editor acoplado los avisos (los del Rack y el de la ventana con boton) quedan fuera del
// hueco. Sin ventanas ni entrada del sistema. Nombres de TEST_CASE solo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <functional>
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

struct Rig
{
    Rig()
    {
        std::string error;
        REQUIRE(
            MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, EditionLimits::unlimited(), mock, error));
        for (const std::uint32_t id : {3u, 4u, 2u})
            mock->setHasEditor(PluginId{id}, true);
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*mock, o);
        shell->setSize(1366, 768);
        shell->setTextFocusProbe([] { return false; });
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
    FloatingEditors& floats()
    {
        return rack().floatingEditors();
    }
    int count(Kind kind) const
    {
        int n = 0;
        for (const auto& c : mock->editorCalls())
            n += c.kind == kind ? 1 : 0;
        return n;
    }
    EditorStatus editor(std::uint32_t id) const
    {
        return mock->pluginDetail(PluginId{id}).editor;
    }
    /// Abre la flotante de `id` y la coloca con su esquina en (x, y).
    void openFloat(std::uint32_t id, int x, int y)
    {
        mock->setEditorNaturalSize(PluginId{id}, 480, 352, true,
                                   false); // el motor real publica el tamaño de la ventana
        REQUIRE(floats().open(PluginId{id}, false) == FloatingEditors::OpenResult::Opened);
        REQUIRE(editor(id) == EditorStatus::Visible);
        mock->simulateEditorMoved(PluginId{id}, x, y);
        floats().refresh(true);
        REQUIRE(mock->pluginDetail(PluginId{id}).placement.width > 0);
    }
    void openPanel()
    {
        REQUIRE(rack().runAction("plugin:pl3") == "ok");
        REQUIRE(rack().pluginScreenVisible());
        REQUIRE(editor(3) == EditorStatus::Visible);
    }
    juce::Rectangle<int> gap()
    {
        const auto g = rack().pluginScreen()->editorPlacement();
        return {g.x, g.y, g.width, g.height};
    }
    std::unique_ptr<MockEngine> mock;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 0;
};

} // namespace

TEST_CASE_METHOD(JuceFixture, "ws128 shell: the palette hides only the floating window under it and restores it",
                 "[ws128][shell][floating]")
{
    Rig r;
    r.openFloat(4, 300, 200);   // bajo la paleta (la app mide 1366x768 en el origen)
    r.openFloat(2, 4000, 3000); // fuera de la ventana de la app
    const int hides = r.count(Kind::Hide);
    r.shell->openPalette();
    r.tick();
    REQUIRE(r.shell->paletteVisible());
    CHECK(r.editor(4) == EditorStatus::Hidden);
    CHECK(r.editor(2) == EditorStatus::Visible); // la que no solapa no cambia
    CHECK(r.count(Kind::Hide) == hides + 1);
    CHECK(r.floats().hiddenByCoverCount() == 1);
    CHECK(r.floats().contains(PluginId{4})); // oculta, no cerrada: sigue en el conjunto
    const int shows = r.count(Kind::Show);
    r.shell->closePalette();
    r.tick();
    CHECK(r.editor(4) == EditorStatus::Visible);
    CHECK(r.editor(2) == EditorStatus::Visible);
    CHECK(r.count(Kind::Show) == shows + 1);
    CHECK(r.count(Kind::Close) == 0);
    CHECK(r.floats().hiddenByCoverCount() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws128 shell: every covering layer hides an overlapped floating window",
                 "[ws128][shell][floating]")
{
    struct Layer
    {
        const char* name;
        std::function<void(Rig&)> open, close;
    };
    const std::vector<Layer> layers = {
        {"settings", [](Rig& r) { r.shell->openSettings(SettingsSection::Appearance); },
         [](Rig& r) { r.shell->closeSettings(); }},
        {"palette", [](Rig& r) { r.shell->openPalette(); }, [](Rig& r) { r.shell->closePalette(); }},
        {"pairing", [](Rig& r) { r.shell->openPairing(); }, [](Rig& r) { r.shell->closePairing(); }},
        {"close-dialog", [](Rig& r)
         { r.shell->showCloseView(describeClose({true, ConnectionStatus::Connected, true, false, true, "Show"})); },
         [](Rig& r) { r.shell->hideClosePanel(); }},
    };
    for (const auto& layer : layers)
    {
        INFO("capa: " << layer.name);
        Rig r;
        r.openFloat(4, 500, 300);
        layer.open(r);
        r.tick();
        CHECK(r.editor(4) == EditorStatus::Hidden);
        CHECK(r.count(Kind::Close) == 0);
        layer.close(r);
        r.tick();
        CHECK(r.editor(4) == EditorStatus::Visible);
        CHECK(r.count(Kind::Close) == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws128 shell: a floating window outside every layer is never touched",
                 "[ws128][shell][floating]")
{
    Rig r;
    r.openFloat(4, 4000, 3000);
    const int hides = r.count(Kind::Hide);
    r.shell->openSettings(SettingsSection::Appearance);
    r.tick();
    r.shell->openPalette();
    r.tick();
    r.shell->openPairing();
    r.tick();
    CHECK(r.editor(4) == EditorStatus::Visible);
    CHECK(r.count(Kind::Hide) == hides);
    r.shell->closePairing();
    r.tick();
    CHECK(r.count(Kind::Show) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws128 shell: a floating window hidden by a layer is not taken for one the user closed",
                 "[ws128][shell][floating]")
{
    Rig r;
    r.openFloat(4, 300, 200);
    r.shell->openPalette();
    r.tick();
    REQUIRE(r.editor(4) == EditorStatus::Hidden);
    for (int i = 0; i < 5; ++i)
    {
        r.floats().refresh(true);
        r.tick();
    }
    CHECK(r.floats().contains(PluginId{4}));
    CHECK(r.count(Kind::Close) == 0);
    r.shell->closePalette();
    r.tick();
    CHECK(r.editor(4) == EditorStatus::Visible);
}

TEST_CASE_METHOD(JuceFixture, "ws128 shell: with an owned window the same rule applies",
                 "[ws128][shell][floating][owner]")
{
    Rig r;
    r.mock->setEditorOwnerSupport(true);
    r.openFloat(4, 300, 200);
    r.shell->openPalette();
    r.tick();
    CHECK(r.editor(4) == EditorStatus::Hidden);
    r.shell->closePalette();
    r.tick();
    CHECK(r.editor(4) == EditorStatus::Visible);
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws128 shell: minimising while a layer hides a floating window keeps the order of restores",
                 "[ws128][shell][floating][window]")
{
    Rig r;
    r.openFloat(4, 300, 200);
    r.shell->openPalette();
    r.tick();
    REQUIRE(r.editor(4) == EditorStatus::Hidden);
    r.floats().windowMinimised(true);
    r.floats().windowMinimised(false); // restaurar con la capa abierta: la ventana sigue oculta
    CHECK(r.editor(4) == EditorStatus::Hidden);
    r.floats().windowMinimised(true);
    r.shell->closePalette(); // la capa se cierra con la app minimizada: vuelve al restaurar, no antes
    r.tick();
    CHECK(r.editor(4) == EditorStatus::Hidden);
    r.floats().windowMinimised(false);
    CHECK(r.editor(4) == EditorStatus::Visible);
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws128 shell: closing a floating window hidden by a layer forgets it",
                 "[ws128][shell][floating]")
{
    Rig r;
    r.openFloat(4, 300, 200);
    r.shell->openPalette();
    r.tick();
    REQUIRE(r.floats().hiddenByCoverCount() == 1);
    CHECK(r.floats().closeAll() == 1);
    CHECK(r.floats().hiddenByCoverCount() == 0);
    r.shell->closePalette();
    r.tick();
    CHECK(r.count(Kind::Show) == 0); // no se resucita una ventana cerrada
}

// ---- Avisos fuera del hueco
// -----------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws128 shell: with a docked editor the reason line and the indicator stay above the gap and nothing "
                 "moves without it",
                 "[ws128][shell][notices]")
{
    // WS-253 (a): sin avisos flotantes, lo que se ve es la línea de motivo (franja de modos) y el indicador (barra
    // superior), siempre por encima del hueco: no hay nada que apartar ni que volver a bajar.
    Rig r;
    r.rack().showReason("Primer aviso");
    r.rack().showReason("Segundo aviso");
    r.rack().resized();
    const auto lineBefore = r.rack().modeBar().reasonArea();
    const auto indicatorBefore = r.rack().topBar().indicator().getBounds();
    REQUIRE(r.rack().reasonLine().active());
    r.openPanel();
    r.rack().resized();
    const auto gap = r.gap();
    const juce::Rectangle<int> hueco(gap.getX(), gap.getY(), gap.getWidth(), gap.getHeight());
    const auto line = r.rack().modeBar().localAreaToGlobal(r.rack().modeBar().reasonArea());
    CHECK_FALSE(line.isEmpty());
    CHECK_FALSE(line.intersects(hueco));
    CHECK_FALSE(r.rack().topBar().indicator().getScreenBounds().intersects(hueco));
    CHECK(r.rack().modeBar().reasonArea().getY() >= 0);
    // Esc: vuelve al Rack y todo está donde estaba.
    REQUIRE(r.rack().pluginScreen()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    r.rack().resized();
    CHECK(r.rack().modeBar().reasonArea() == lineBefore);
    CHECK(r.rack().topBar().indicator().getBounds() == indicatorBefore);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws128 shell: a reason posted before the panel opens stays out of the gap once the editor docks",
                 "[ws128][shell][notices]")
{
    Rig r;
    r.rack().showReason("Aviso");
    r.rack().resized();
    r.openPanel();
    r.rack().resized();
    const auto gap = r.gap();
    const auto line = r.rack().modeBar().localAreaToGlobal(r.rack().modeBar().reasonArea());
    CHECK_FALSE(line.intersects(juce::Rectangle<int>(gap.getX(), gap.getY(), gap.getWidth(), gap.getHeight())));
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws128 shell: the report entry and its button live in the list, which covers the docked editor only while open",
    "[ws128][shell][toast]")
{
    Rig r;
    r.openPanel();
    r.mock->setDiagnosticsFolder("C:/tmp/diagnostics");
    r.shell->onChooseSavePath = [](const std::string&, std::function<void(const std::string&)> chosen)
    { chosen("C:/tmp/diagnostics/informe.md"); };
    r.shell->exportDiagnosticsAs(); // el informe guardado es una entrada de la lista con el botón «Abrir carpeta»
    r.tick();
    CHECK_FALSE(r.shell->noticeVisible());       // ya no sale ninguna caja
    CHECK_FALSE(r.shell->alertListOpen());       // y la lista no se abre sola
    CHECK(r.editor(3) == EditorStatus::Visible); // con el editor acoplado a la vista
    REQUIRE(r.shell->noticeCenter().contains("diagnostics.saved"));
    // Abrir la lista (un toque en el indicador) oculta el editor mientras dure; su botón es un objetivo táctil.
    r.shell->openAlertList();
    r.tick();
    CHECK(r.editor(3) == EditorStatus::Hidden);
    int row = -1;
    for (int i = 0; i < r.shell->alertsList().rowCount(); ++i)
        if (r.shell->alertsList().actionButton(i) != nullptr)
            row = i;
    REQUIRE(row >= 0);
    auto* open = r.shell->alertsList().actionButton(row);
    CHECK(open->getHeight() >= 44); // sigue siendo un objetivo tactil
    CHECK(r.shell->getLocalBounds().contains(
        r.shell->getLocalArea(&r.shell->rack().cutsPanel(), r.shell->rack().cutsPanel().cardBounds())));
    r.shell->closeAlertList();
    r.tick();
    CHECK(r.editor(3) == EditorStatus::Visible);
    // Sin editor acoplado, la lista abre igual y no oculta nada.
    REQUIRE(r.rack().pluginScreen()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    r.tick();
    r.shell->openAlertList();
    r.tick();
    CHECK(r.shell->alertListOpen());
    CHECK(r.shell->getLocalArea(&r.shell->rack().cutsPanel(), r.shell->rack().cutsPanel().cardBounds()).getBottom() >
          r.shell->getHeight() / 8);
    r.shell->closeAlertList();
}

// ---- Margen de 3 s tras el editor.show de la restauracion
// ---------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws128 shell: refresh keeps a restored floating window within the grace margin and closes it after",
                 "[ws128][shell][floating][grace]")
{
    // El motor responde al editor.show de forma diferida: tras cerrar la capa el estado sigue diciendo «oculta».
    Rig r;
    r.openFloat(4, 300, 200);
    r.shell->openPalette();
    r.tick();
    REQUIRE(r.editor(4) == EditorStatus::Hidden);
    r.mock->setDeferEditorShow(true); // el motor aun no ha respondido al editor.show
    r.shell->closePalette();          // editor.show enviado
    r.tick();
    REQUIRE(r.editor(4) == EditorStatus::Hidden);
    r.floats().refresh(true);
    CHECK(r.floats().contains(PluginId{4})); // dentro del margen no se toma por cerrada
    CHECK(r.count(Kind::Close) == 0);
    juce::Thread::sleep(3200); // pasado el margen sin que el show vuelva
    r.floats().refresh(true);
    CHECK_FALSE(r.floats().contains(PluginId{4})); // ahora si: el usuario la cerro
}

TEST_CASE_METHOD(JuceFixture, "ws128 shell: the deferred show that arrives inside the margin keeps the window",
                 "[ws128][shell][floating][grace]")
{
    Rig r;
    r.openFloat(4, 300, 200);
    r.shell->openPalette();
    r.tick();
    r.mock->setDeferEditorShow(true);
    r.shell->closePalette();
    r.tick();
    r.floats().refresh(true);
    REQUIRE(r.editor(4) == EditorStatus::Hidden);
    CHECK(r.floats().contains(PluginId{4}));
    r.mock->completeDeferredEditorShows(); // llega la respuesta dentro del margen
    r.floats().refresh(true);
    CHECK(r.editor(4) == EditorStatus::Visible);
    CHECK(r.floats().contains(PluginId{4}));
    juce::Thread::sleep(3200);
    r.floats().refresh(true);
    CHECK(r.floats().contains(PluginId{4}));
    CHECK(r.count(Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws128 shell: a restored window that answers in time is never closed by refresh",
                 "[ws128][shell][floating][grace]")
{
    Rig r;
    r.openFloat(4, 300, 200);
    r.shell->openPalette();
    r.tick();
    r.shell->closePalette();
    r.tick();
    REQUIRE(r.editor(4) == EditorStatus::Visible); // el show volvio a tiempo
    juce::Thread::sleep(3200);
    r.floats().refresh(true);
    CHECK(r.floats().contains(PluginId{4}));
    CHECK(r.count(Kind::Close) == 0);
}
