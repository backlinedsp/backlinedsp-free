// WS-153 (fase c, ronda 3): el panel de cortes DENTRO de la ventana principal (AppShell), offscreen y sobre MockEngine:
//  - cualquier capa de la ventana (paleta por atajo y por botón, Ajustes, emparejado, diálogo de cierre) cierra el
//  panel y
//    no deja un velo que se coma el primer toque;
//  - con el panel abierto, PÁNICO, SHOW y los cues reciben el primer toque (despacho real de JUCE sobre la ventana);
//  - el modo «?» (la capa de ayuda de la ventana) enseña la ayuda del contador y de los controles del panel sin
//  ejecutar
//    nada, y Esc cierra en orden: primero el modo ayuda y después el panel.
// Sin ventanas de escritorio, sin entrada del sistema. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr std::int64_t kNow = 1'800'000'000'000;

CutEntry cutEntry(std::uint64_t seq, CutKind kind, std::int64_t agoMs)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.source = "callback";
    e.valueMs = 23.0;
    e.periodMs = 5.333;
    e.msSinceStreamStart = 220'000.0;
    e.atMs = kNow - agoMs;
    e.wallTimeMs = kNow - agoMs;
    e.wallTime = "2026-11-12T21:07:42.000+01:00";
    return e;
}

struct ShellRig
{
    explicit ShellRig(Density d = Density::Normal, int width = 1366, int height = 900)
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o;
        o.density = d;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->setTextFocusProbe([] { return false; });
        shell->setVisible(true); // sin ventana: sólo la marca, para que getComponentAt recorra el árbol
        shell->refresh(now);
        shell->rack().topBar().setClock([] { return kNow; });
        shell->rack().cutsPanel().setClock([] { return kNow; });
        CutsSummary s;
        s.known = true;
        s.overload = 1;
        s.late = 2;
        s.total = 3;
        s.since = CutsSince{0, kNow - 600'000, "2026-11-12T21:04:00.000+01:00", SinceReason::Open};
        s.last = cutEntry(5, CutKind::Late, 12'000);
        s.lastSeq = 5;
        engine->injectCutsLog(
            {cutEntry(3, CutKind::Overload, 300'000), cutEntry(4, CutKind::Late, 100'000), s.last.value()});
        engine->injectCuts(s);
        tick();
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    void openPanel()
    {
        shell->rack().topBar().cutsCounter().onClick();
        REQUIRE(shell->rack().cutsPanel().isOpen());
    }
    [[nodiscard]] juce::Point<int> centreOf(juce::Component& c) const
    {
        return shell->getLocalArea(c.getParentComponent(), c.getBounds()).getCentre();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos, bool down = true)
{
    const auto t = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            down ? juce::ModifierKeys::leftButtonModifier : juce::ModifierKeys(), 1.0f, 0.0f, 0.0f,
                            0.0f, 0.0f, &c, &c, t, pos.toFloat(), t, 1, false);
}

/// El toque a lo que hay en `at` (despacho de JUCE sobre la ventana): baja y sube sobre quien lo recibe.
juce::Component* touch(ShellRig& rig, juce::Point<int> at)
{
    auto* target = rig.shell->getComponentAt(at);
    REQUIRE(target != nullptr);
    const auto local = target->getLocalPoint(rig.shell.get(), at);
    target->mouseDown(mouseAt(*target, local));
    target->mouseUp(mouseAt(*target, local, false));
    return target;
}

void requirePanelGone(ShellRig& rig)
{
    auto& panel = rig.shell->rack().cutsPanel();
    CHECK_FALSE(panel.isOpen());
    CHECK_FALSE(panel.isVisible());
    CHECK(rig.shell->rack().topBar().cutsCounter().getTitle().contains("Abrir el panel"));
}

const std::vector<Density> kDensities = {Density::Normal, Density::Touch};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws153 shell: every layer of the window closes the cuts panel and leaves no veil that eats a touch",
                 "[ws153][shell][panel][layers]")
{
    for (const auto d : kDensities)
    {
        INFO((d == Density::Touch ? "tactil" : "normal"));
        const auto firstTouchReachesTheRack = [](ShellRig& rig)
        {
            requirePanelGone(rig);
            auto& mute = rig.shell->rack().column(0)->muteToggle();
            CHECK(rig.shell->getComponentAt(rig.centreOf(mute)) == &mute); // el primer toque llega al control
            auto& block = rig.shell->rack().topBar().snapshotBlock();
            CHECK(rig.shell->getComponentAt(rig.centreOf(block)) == &block);
        };
        {
            ShellRig rig(d); // paleta por atajo de teclado (Ctrl/Cmd+K), como una pulsación real que nadie consumió
            rig.openPanel();
            CHECK(rig.shell->keyPressed(juce::KeyPress('k', juce::ModifierKeys::commandModifier, 0)));
            REQUIRE(rig.shell->paletteVisible());
            requirePanelGone(rig);
            rig.shell->closePalette();
            rig.tick();
            firstTouchReachesTheRack(rig);
        }
        {
            ShellRig rig(d); // paleta por el botón y emparejado abierto desde ella
            rig.openPanel();
            rig.shell->rack().modeBar().paletteButton().onClick();
            REQUIRE(rig.shell->paletteVisible());
            requirePanelGone(rig);
            rig.shell->openPairing(); // lo que hace «Emparejar una tablet» de la paleta
            REQUIRE(rig.shell->pairingVisible());
            requirePanelGone(rig);
            rig.shell->closePairing();
            rig.tick();
            firstTouchReachesTheRack(rig);
        }
        {
            ShellRig rig(d); // emparejado abierto directamente
            rig.openPanel();
            rig.shell->openPairing();
            requirePanelGone(rig);
            rig.shell->closePairing();
            firstTouchReachesTheRack(rig);
        }
        {
            ShellRig rig(d); // Ajustes por el icono y por la ventana
            rig.openPanel();
            rig.shell->rack().modeBar().settingsButton().onClick();
            requirePanelGone(rig);
            rig.shell->closeSettings();
            rig.openPanel();
            rig.shell->openSettings();
            REQUIRE(rig.shell->settingsVisible());
            requirePanelGone(rig);
            rig.shell->closeSettings();
            rig.tick();
            firstTouchReachesTheRack(rig);
        }
        {
            ShellRig rig(d); // diálogo de cierre (aquí el de «guardando»)
            rig.openPanel();
            rig.shell->showSaving();
            REQUIRE(rig.shell->closePanelVisible());
            requirePanelGone(rig);
            rig.shell->hideClosePanel();
            rig.tick();
            firstTouchReachesTheRack(rig);
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws153 shell: PANIC, SHOW and the cue buttons answer the first touch with the panel open",
                 "[ws153][shell][panel][panic]")
{
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        INFO((d == Density::Touch ? "tactil" : "normal"));
        rig.openPanel();
        auto& top = rig.shell->rack().topBar();
        auto& panel = rig.shell->rack().cutsPanel();

        const auto cue = rig.engine->state().activeSnapshotIndex;
        CHECK(touch(rig, rig.centreOf(top.nextButton())) == &top.nextButton());
        CHECK(rig.engine->state().activeSnapshotIndex == cue + 1);
        CHECK(touch(rig, rig.centreOf(top.prevButton())) == &top.prevButton());
        CHECK(rig.engine->state().activeSnapshotIndex == cue);
        CHECK(touch(rig, rig.centreOf(top.showSwitch())) == &top.showSwitch());
        CHECK(rig.engine->state().showMode);
        CHECK(touch(rig, rig.centreOf(top.panicButton())) == &top.panicButton());
        CHECK(rig.engine->state().panic.on);
        CHECK(panel.isOpen()); // ninguno de los cuatro cerró el panel ni costó un segundo toque
    }
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws153 shell: in help mode the window layer explains the counter and the panel controls without running them",
    "[ws153][shell][panel][mode]")
{
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        INFO((d == Density::Touch ? "tactil" : "normal"));
        rig.openPanel();
        auto& shell = *rig.shell;
        auto& panel = shell.rack().cutsPanel();
        auto& layer = shell.helpLayer();
        const auto before = rig.engine->state().io.xruns;
        const auto diagnosticsBefore = rig.engine->diagnostics().seq;

        // «?» sigue siendo pulsable con el panel abierto y pone la capa de ayuda de la ventana.
        CHECK(touch(rig, rig.centreOf(shell.rack().modeBar().helpButton())) == &shell.rack().modeBar().helpButton());
        REQUIRE(shell.rack().helpMode());
        REQUIRE(layer.isVisible());
        CHECK(panel.isOpen());

        const auto tapLayer = [&](juce::Component& target)
        {
            const auto at = rig.centreOf(target);
            INFO("punto " << at.x << "," << at.y << " en una ventana de " << shell.getWidth() << "x"
                          << shell.getHeight() << "; control " << target.getBounds().toString() << " visible "
                          << target.isVisible());
            CHECK(shell.getComponentAt(at) == &layer);
            layer.mouseDown(mouseAt(layer, at));
            layer.mouseUp(mouseAt(layer, at, false));
            REQUIRE(layer.bubbleVisible());
            CHECK(layer.bubbleOwner() == &target);
            CHECK(layer.bubbleText() == help::textFor(&target));
        };
        tapLayer(shell.rack().topBar().cutsCounter());
        CHECK(layer.bubbleText().contains("Cortes de audio (xruns)"));
        CHECK(panel.isOpen()); // tocar el contador en modo ayuda no cierra ni abre nada
        tapLayer(panel.resetButton());
        CHECK(layer.bubbleText().contains("No borra el historial"));
        panel.scrollToEnd(); // «Exportar» y el filtro están al final del cuerpo: se desplaza hasta ellos
        tapLayer(panel.exportButton());
        tapLayer(panel.filterButton(cuts::HistoryFilter::All));
        tapLayer(panel.closeButton());
        // Nada se ejecutó: ni el reinicio, ni el informe, ni el cierre; el panel sigue abierto.
        CHECK(rig.engine->state().io.xruns == before);
        CHECK(rig.engine->diagnostics().seq == diagnosticsBefore);
        CHECK(panel.filter() == cuts::HistoryFilter::SinceReset);
        CHECK(panel.isOpen());

        // Esc en orden: el primero sale del modo ayuda (el panel sigue), el segundo cierra el panel, el tercero sigue.
        const juce::KeyPress esc(juce::KeyPress::escapeKey);
        CHECK_FALSE(panel.keyPressed(esc)); // el panel con el foco tampoco se lleva el primer Esc: es del modo ayuda
        CHECK(panel.isOpen());
        CHECK(shell.keyPressed(esc));
        CHECK_FALSE(shell.rack().helpMode());
        CHECK_FALSE(layer.isVisible());
        CHECK(panel.isOpen());
        CHECK(shell.keyPressed(esc));
        CHECK_FALSE(panel.isOpen());
        CHECK_FALSE(panel.isVisible());
        CHECK_FALSE(shell.keyPressed(esc));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws153 shell: Escape through the Rack also goes help mode first, then the panel",
                 "[ws153][shell][panel][mode]")
{
    ShellRig rig;
    rig.openPanel();
    auto& rack = rig.shell->rack();
    const juce::KeyPress esc(juce::KeyPress::escapeKey);
    rack.setHelpMode(true);
    // El Rack (donde llega el Esc si el foco está en un hijo suyo) sigue el mismo orden.
    CHECK(rack.keyPressed(esc));
    CHECK_FALSE(rack.helpMode());
    CHECK(rack.cutsPanel().isOpen());
    CHECK(rack.cutsPanel().keyPressed(esc)); // sin modo ayuda, el panel con el foco se cierra con Esc
    CHECK_FALSE(rack.cutsPanel().isOpen());
}
