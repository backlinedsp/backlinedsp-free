// WS-234: el ojo («flotante») de una tarjeta del Rack con DOS plugins con editor en el mismo canal abre sólo el editor
// de ESE plugin, en su ventana flotante, y nunca el del otro (ni incrustado). Widgets JUCE sin ventana sobre
// MockEngine: cuenta las órdenes de editor que llegan al motor. Nombres de TEST_CASE sólo ASCII; etiqueta [ws234].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <iostream>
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

using Kind = MockEngine::EditorCall::Kind;

/// 1 «Voz» [pl1, pl2], 2 «Bajo» [pl3].
SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    s.channels = {voz, bajo};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo")};
    s.nextId.ch = 3;
    s.nextId.pl = 4;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal)
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), 600, 536);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        // Como en producción: la pantalla de plugin abre su editor sola (autoOpen permitido)
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(d == Density::Touch ? 1920 : 1366, d == Density::Touch ? 1080 : 768);
        rack->setVisible(true);
    }
    ~Rig()
    {
        if (rack)
            rack->floatingEditors().closeAll();
    }
    PluginCardView* card(PluginId id)
    {
        for (int i = 0; i < rack->columnCount(); ++i)
            if (auto* c = rack->column(i)->cards().cardFor(id))
                return c;
        return nullptr;
    }
    void eye(std::uint32_t plugin)
    {
        auto* c = card(pl(plugin));
        REQUIRE(c != nullptr);
        REQUIRE(c->eyeButton().isVisible());
        c->eyeButton().onClick();
    }
    /// Órdenes de editor de un plugin desde la marca `from`.
    int callsSince(std::size_t from, std::uint32_t plugin) const
    {
        int n = 0;
        const auto& calls = engine->editorCalls();
        for (std::size_t i = from; i < calls.size(); ++i)
            n += calls[i].plugin == pl(plugin) ? 1 : 0;
        return n;
    }
    /// Una sola orden Open de `plugin` flotante (marco nativo) y NINGUNA del otro.
    void checkOnlyFloating(std::size_t from, std::uint32_t plugin, std::uint32_t other)
    {
        INFO("ojo del plugin " << plugin << ", el otro es " << other);
        CHECK(callsSince(from, other) == 0);
        int opens = 0;
        const auto& calls = engine->editorCalls();
        for (std::size_t i = from; i < calls.size(); ++i)
        {
            if (!(calls[i].plugin == pl(plugin)))
                continue;
            if (calls[i].kind == Kind::Open)
            {
                ++opens;
                CHECK(calls[i].placement.frame == EditorFrame::Native);
            }
        }
        CHECK(opens == 1);
        CHECK(rack->floatingEditors().contains(pl(plugin)));
        CHECK_FALSE(rack->floatingEditors().contains(pl(other)));
        CHECK(engine->pluginDetail(pl(plugin)).editor == EditorStatus::Visible);
        CHECK(engine->pluginDetail(pl(other)).editor != EditorStatus::Visible);
    }
    /// Defensa: ningún editor visible que no sea flotante si la pantalla de plugin no está a la vista.
    void checkNoDockedEditorWithoutScreen()
    {
        if (rack->pluginScreenVisible())
            return;
        for (std::uint32_t n = 1; n <= 3; ++n)
            if (engine->pluginDetail(pl(n)).editor == EditorStatus::Visible)
                CHECK(rack->floatingEditors().contains(pl(n)));
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws234 eye: the eye of A opens only A floating, then the eye of B only B",
                 "[ws234][widget][eye]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d);
        r.rack->showMode(Mode::Rack);
        std::size_t mark = r.engine->editorCalls().size();
        r.eye(1);
        r.checkOnlyFloating(mark, 1, 2);
        r.checkNoDockedEditorWithoutScreen();
        mark = r.engine->editorCalls().size();
        r.eye(2);
        CHECK(r.callsSince(mark, 1) == 0);
        CHECK(r.rack->floatingEditors().contains(pl(1)));
        CHECK(r.rack->floatingEditors().contains(pl(2)));
        r.checkNoDockedEditorWithoutScreen();
    }
}

TEST_CASE_METHOD(JuceFixture, "ws234 eye: the eye of B alone opens only B", "[ws234][widget][eye]")
{
    Rig r;
    const auto mark = r.engine->editorCalls().size();
    r.eye(2);
    r.checkOnlyFloating(mark, 2, 1);
}

TEST_CASE_METHOD(JuceFixture, "ws234 eye: after opening and closing the plugin screen", "[ws234][widget][eye]")
{
    for (const std::uint32_t which : {1u, 2u})
    {
        Rig r;
        r.rack->showPluginScreen(true, pl(2));
        REQUIRE(r.rack->pluginScreenVisible());
        r.rack->showPluginScreen(false);
        r.rack->showMode(Mode::Rack);
        const auto mark = r.engine->editorCalls().size();
        r.eye(which);
        r.checkOnlyFloating(mark, which, which == 1 ? 2 : 1);
        r.checkNoDockedEditorWithoutScreen();
    }
}

TEST_CASE_METHOD(JuceFixture, "ws234 eye: after opening and closing the library side drawer", "[ws234][widget][eye]")
{
    for (const std::uint32_t which : {1u, 2u})
    {
        Rig r;
        r.rack->showPluginScreen(true, pl(1));
        REQUIRE(r.rack->pluginScreenVisible());
        r.rack->pluginScreen()->chainColumn().addButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
        r.rack->closeLibrarySide(true);
        r.rack->showPluginScreen(false);
        r.rack->showMode(Mode::Rack);
        const auto mark = r.engine->editorCalls().size();
        r.eye(which);
        r.checkOnlyFloating(mark, which, which == 1 ? 2 : 1);
        r.checkNoDockedEditorWithoutScreen();
    }
}

TEST_CASE_METHOD(JuceFixture, "ws234 eye: with an app layer shown and dismissed (persistent notice)",
                 "[ws234][widget][eye]")
{
    for (const std::uint32_t which : {1u, 2u})
    {
        Rig r;
        r.rack->showPluginScreen(true, pl(1));
        r.rack->showPluginScreen(false);
        r.rack->showMode(Mode::Rack);
        r.rack->setEditorCovered(true);
        r.rack->setEditorCovered(false);
        const auto mark = r.engine->editorCalls().size();
        r.eye(which);
        r.checkOnlyFloating(mark, which, which == 1 ? 2 : 1);
        r.rack->setEditorCovered(true); // ahora el aviso sale con la ventana ya abierta
        r.rack->setEditorCovered(false);
        r.checkNoDockedEditorWithoutScreen();
        CHECK(r.callsSince(mark, which == 1 ? 2 : 1) == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws234 eye: the eye with the plugin screen open on another channel",
                 "[ws234][widget][eye]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(3));
    REQUIRE(r.rack->pluginScreenVisible());
    const auto mark = r.engine->editorCalls().size();
    r.rack->toggleFloatingEditor(pl(1));
    CHECK(r.callsSince(mark, 2) == 0);
    CHECK(r.rack->floatingEditors().contains(pl(1)));
    CHECK_FALSE(r.rack->floatingEditors().contains(pl(2)));
}

// El estado imposible: la pantalla de plugin oculta (su estado quedó con el editor «visible» porque la respuesta del
// motor llega después de ocultarla) nunca manda órdenes de editor: ningún editor incrustado sin la pantalla a la vista.
TEST_CASE_METHOD(JuceFixture, "ws234 eye: a hidden plugin screen with a stale docked editor sends no editor orders",
                 "[ws234][widget][eye]")
{
    for (const std::uint32_t which : {1u, 2u})
    {
        Rig r;
        r.rack->showPluginScreen(true, pl(2));
        REQUIRE(r.rack->pluginScreenVisible());
        auto* screen = r.rack->pluginScreen();
        REQUIRE(screen->editorDocked()); // el editor de B está incrustado en la pantalla (Open con marco None)
        // Lo que pasa con el motor real: la pantalla ya está oculta cuando llega la respuesta del `editor.hide`, así
        // que nadie le refresca el estado y conserva el editor «visible» (estado viejo), con el seguimiento del hueco
        // libre.
        screen->setVisible(false);
        screen->releaseEditor();
        REQUIRE(screen->editorDocked()); // estado viejo: sigue creyendo que el editor está incrustado
        const auto mark = r.engine->editorCalls().size();
        r.eye(which);
        // El seguimiento del hueco va por un temporizador de 16 ms: se deja correr el bucle de mensajes
        juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
        const std::uint32_t other = which == 1 ? 2 : 1;
        INFO("ojo del plugin " << which << ", el otro es " << other);
        // La pantalla oculta no manda NADA (ni `editor.show` con la colocación del hueco) y el ojo sólo toca el suyo
        CHECK(r.callsSince(mark, other) == 0);
        CHECK(r.rack->floatingEditors().contains(pl(which)));
        CHECK_FALSE(r.rack->floatingEditors().contains(pl(other)));
        r.rack->floatingEditors().closeAll();
        for (std::size_t i = mark; i < r.engine->editorCalls().size(); ++i)
        {
            const auto& c = r.engine->editorCalls()[i];
            if (c.withPlacement)
                CHECK(c.placement.frame != EditorFrame::None);
        }
    }
}

// La secuencia del informe: entrar en la pantalla de plugin de A (canal 1), volver al Rack y tocar el ojo de un plugin
// de OTRO canal. A no recibe ninguna orden y ningún editor incrustado queda visible con la pantalla oculta. Variantes:
// Volver con el lateral abierto, cerrar con Escape, A añadido desde el lateral y el ojo del propio A.
namespace
{
enum class Leave
{
    Back,
    BackWithSide,
    Escape,
    AddedFromSide
};

void runOwnerSequence(Leave how, std::uint32_t eyeOf)
{
    Rig r;
    r.rack->showPluginScreen(true, pl(1));
    REQUIRE(r.rack->pluginScreenVisible());
    auto* screen = r.rack->pluginScreen();
    std::uint32_t visited = 1;
    if (how == Leave::BackWithSide || how == Leave::AddedFromSide)
    {
        screen->chainColumn().addButton().onClick();
        REQUIRE(r.rack->librarySideOpen());
    }
    if (how == Leave::AddedFromSide)
    {
        REQUIRE(r.engine->addPlugin(ch(1), "Nuevo") == CommandResult::Ok);
        r.engine->setHasEditor(pl(4), true);
        r.rack->pluginsView()->onPicked();
        REQUIRE(r.rack->pluginScreenVisible());
        visited = 4;
    }
    if (how == Leave::Escape)
        screen->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
    else
        screen->close();
    REQUIRE_FALSE(r.rack->pluginScreenVisible());
    r.rack->showMode(Mode::Rack);
    const auto mark = r.engine->editorCalls().size();
    r.eye(eyeOf);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
    INFO("visitado " << visited << ", ojo de " << eyeOf);
    if (eyeOf != visited)
        CHECK(r.callsSince(mark, visited) == 0); // el editor de la pantalla anterior no reaparece
    CHECK(r.rack->floatingEditors().contains(pl(eyeOf)));
    for (std::uint32_t n = 1; n <= 4; ++n)
        if (r.engine->pluginDetail(pl(n)).editor == EditorStatus::Visible)
            CHECK(r.rack->floatingEditors().contains(pl(n))); // ningún incrustado visible sin la pantalla
    for (std::size_t i = mark; i < r.engine->editorCalls().size(); ++i)
        if (r.engine->editorCalls()[i].withPlacement)
            CHECK(r.engine->editorCalls()[i].placement.frame != EditorFrame::None);
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws234 owner sequence: edit in channel 1, back, eye in channel 2", "[ws234][widget][eye]")
{
    runOwnerSequence(Leave::Back, 3);
    runOwnerSequence(Leave::BackWithSide, 3);
    runOwnerSequence(Leave::Escape, 3);
    runOwnerSequence(Leave::AddedFromSide, 3);
}

TEST_CASE_METHOD(JuceFixture, "ws234 owner sequence: the eye of the visited plugin itself", "[ws234][widget][eye]")
{
    runOwnerSequence(Leave::Back, 1);
    runOwnerSequence(Leave::Escape, 1);
}

// ---- Estado viejo (WS-234, ronda de QA): el motor real responde al `editor.hide` DESPUÉS de ocultarse la pantalla; el
// mock lo reproduce con `setDeferEditorHide`. Todos parten de «pantalla de plugin oculta con el editor viejo visible».
namespace
{
/// Entra en la pantalla de `plugin` (editor incrustado) y vuelve al Rack con el `editor.hide` aún sin contestar.
void makeStale(Rig& r, std::uint32_t plugin)
{
    r.engine->setDeferEditorHide(true);
    r.rack->showPluginScreen(true, pl(plugin));
    REQUIRE(r.rack->pluginScreenVisible());
    REQUIRE(r.rack->pluginScreen()->editorDocked());
    r.rack->showPluginScreen(false);
    r.rack->showMode(Mode::Rack);
    REQUIRE(r.engine->pluginDetail(pl(plugin)).editor == EditorStatus::Visible); // el estado viejo
}

void settleLoop(int ms = 200)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}

int hides(const Rig& r, std::uint32_t plugin)
{
    int n = 0;
    for (const auto& c : r.engine->editorCalls())
        n += c.kind == Kind::Hide && c.plugin == pl(plugin) ? 1 : 0;
    return n;
}

int opensSince(const Rig& r, std::size_t from, std::uint32_t plugin)
{
    int n = 0;
    for (std::size_t i = from; i < r.engine->editorCalls().size(); ++i)
        n += r.engine->editorCalls()[i].kind == Kind::Open && r.engine->editorCalls()[i].plugin == pl(plugin) ? 1 : 0;
    return n;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws234 stale: the eye of another plugin leaves the stale editor alone",
                 "[ws234][widget][stale]")
{
    for (const std::uint32_t which : {1u, 3u})
    {
        Rig r;
        makeStale(r, 2);
        const auto mark = r.engine->editorCalls().size();
        r.eye(which);
        settleLoop();
        CHECK(r.callsSince(mark, 2) == 0);
        CHECK(r.rack->floatingEditors().contains(pl(which)));
        r.engine->completeDeferredEditorHides();
        r.checkNoDockedEditorWithoutScreen();
    }
}

TEST_CASE_METHOD(JuceFixture, "ws234 stale: re-entering the same plugin opens its editor once",
                 "[ws234][widget][stale]")
{
    Rig r;
    makeStale(r, 2);
    r.engine->completeDeferredEditorHides();
    r.engine->setDeferEditorHide(false);
    const auto mark = r.engine->editorCalls().size();
    r.rack->showPluginScreen(true, pl(2));
    settleLoop();
    CHECK(opensSince(r, mark, 2) == 1);
    CHECK(r.rack->pluginScreen()->editorDocked());
}

TEST_CASE_METHOD(JuceFixture, "ws234 stale: entering another plugin (same channel, other channel)",
                 "[ws234][widget][stale]")
{
    for (const std::uint32_t next : {1u, 3u})
    {
        Rig r;
        makeStale(r, 2);
        r.engine->completeDeferredEditorHides();
        r.engine->setDeferEditorHide(false);
        const auto mark = r.engine->editorCalls().size();
        r.rack->showPluginScreen(true, pl(next));
        settleLoop();
        CHECK(r.callsSince(mark, 2) == 0);
        CHECK(opensSince(r, mark, next) == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws234 stale: Floating from the screen, closing it, and two floats",
                 "[ws234][widget][stale]")
{
    Rig r;
    makeStale(r, 2);
    r.engine->completeDeferredEditorHides();
    r.engine->setDeferEditorHide(false);
    r.rack->showPluginScreen(true, pl(1));
    auto* screen = r.rack->pluginScreen();
    const auto mark = r.engine->editorCalls().size();
    screen->floatEditor(true);
    settleLoop();
    CHECK(r.rack->floatingEditors().contains(pl(1)));
    CHECK(r.callsSince(mark, 2) == 0);
    r.rack->showPluginScreen(false);
    r.eye(3); // dos flotantes a la vez
    settleLoop();
    CHECK(r.rack->floatingEditors().contains(pl(1)));
    CHECK(r.rack->floatingEditors().contains(pl(3)));
    CHECK(r.callsSince(mark, 2) == 0);
    r.eye(1); // cerrar la de 1: nada reaparece
    settleLoop();
    CHECK_FALSE(r.rack->floatingEditors().contains(pl(1)));
    CHECK(r.callsSince(mark, 2) == 0);
    r.checkNoDockedEditorWithoutScreen();
}

TEST_CASE_METHOD(JuceFixture, "ws234 stale: the eye on a Chain node after editing, and removing the edited plugin",
                 "[ws234][widget][stale]")
{
    {
        Rig r;
        makeStale(r, 2);
        r.rack->showChain(true);
        REQUIRE(r.rack->chainView() != nullptr);
        const auto mark = r.engine->editorCalls().size();
        r.rack->chainView()->onToggleEye(pl(1));
        settleLoop();
        CHECK(r.callsSince(mark, 2) == 0);
        CHECK(r.rack->floatingEditors().contains(pl(1)));
        r.rack->showChain(false);
        r.engine->completeDeferredEditorHides();
        r.checkNoDockedEditorWithoutScreen();
    }
    {
        Rig r;
        makeStale(r, 2);
        REQUIRE(r.engine->removePlugin(pl(2)) == CommandResult::Ok);
        settleLoop();
        r.eye(1);
        settleLoop();
        CHECK(r.rack->floatingEditors().contains(pl(1)));
        CHECK_FALSE(r.rack->pluginScreenVisible());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws234 hide: a parent hiding the Rack releases the editor once and reopens on return",
                 "[ws234][widget][stale]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(2));
    REQUIRE(r.rack->pluginScreen()->editorDocked());
    r.rack->setVisible(false); // como AppShell cuando se ve otra pestaña
    CHECK(hides(r, 2) == 1);
    CHECK(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Hidden);
    const auto mark = r.engine->editorCalls().size();
    r.rack->toggleFloatingEditor(pl(1)); // un cambio de flotantes con el Rack oculto
    settleLoop();
    CHECK(r.callsSince(mark, 2) == 0);
    CHECK(hides(r, 2) == 1); // sin duplicar el `editor.hide`
    r.rack->floatingEditors().closeAll();
    r.rack->setVisible(true);
    settleLoop();
    CHECK(r.rack->pluginScreen()->editorDocked()); // vuelve el editor como al entrar
    CHECK(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible);
}

TEST_CASE_METHOD(JuceFixture, "ws234 hide: changing mode without Back leaves no editor and no orders",
                 "[ws234][widget][stale]")
{
    for (const auto mode : {Mode::Chain, Mode::Cues})
    {
        Rig r;
        r.engine->setDeferEditorHide(true);
        r.rack->showPluginScreen(true, pl(2));
        REQUIRE(r.rack->pluginScreen()->editorDocked());
        r.rack->showMode(mode);
        REQUIRE_FALSE(r.rack->pluginScreenVisible());
        const auto mark = r.engine->editorCalls().size();
        r.rack->toggleFloatingEditor(pl(1));
        settleLoop();
        CHECK(r.callsSince(mark, 2) == 0);
        CHECK(hides(r, 2) == 1);
        r.rack->floatingEditors().closeAll();
    }
}

TEST_CASE_METHOD(JuceFixture, "ws234 guard: an embedded editor visible with the screen hidden is hidden once",
                 "[ws234][widget][guard]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(2));
    r.rack->showPluginScreen(false);
    r.rack->showMode(Mode::Rack);
    REQUIRE(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Hidden);
    const int before = hides(r, 2);
    // El motor (u otro cliente) muestra el editor del hueco con la pantalla oculta: estado imposible
    EditorPlacement hueco;
    hueco.frame = EditorFrame::None;
    hueco.x = 10;
    hueco.y = 10;
    hueco.width = 300;
    hueco.height = 200;
    REQUIRE(r.engine->showEditorAt(pl(2), hueco, EditorFocus{}) == CommandResult::Ok);
    settleLoop();
    CHECK(hides(r, 2) == before + 1); // una sola vez
    CHECK(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Hidden);
    settleLoop(300);
    CHECK(hides(r, 2) == before + 1);
}
