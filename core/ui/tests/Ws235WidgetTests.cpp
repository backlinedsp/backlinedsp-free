// WS-235 (seguimiento de WS-234): casos legítimos que `guardHiddenEditor()` no debe tocar (flotante del mismo plugin,
// editor incrustado con la pantalla a la vista, editor de otro dueño), reanudación del editor al volver a mostrarse el
// Rack (una sola orden, con la respuesta del `editor.hide` diferida) y reentrada en el mismo plugin partiendo del
// estado viejo. Widgets JUCE sin ventana sobre MockEngine. Nombres de TEST_CASE sólo ASCII; etiqueta [ws235].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/EditorOwnership.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>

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
    Rig()
    {
        engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), 600, 536);
        }
        RackViewOptions options;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(1366, 768);
        rack->setVisible(true);
    }
    ~Rig()
    {
        if (rack)
            rack->floatingEditors().closeAll();
    }
    int count(Kind kind, std::uint32_t plugin, std::size_t from = 0) const
    {
        int n = 0;
        const auto& calls = engine->editorCalls();
        for (std::size_t i = from; i < calls.size(); ++i)
            n += calls[i].kind == kind && calls[i].plugin == pl(plugin) ? 1 : 0;
        return n;
    }
    int callsSince(std::size_t from, std::uint32_t plugin) const
    {
        int n = 0;
        const auto& calls = engine->editorCalls();
        for (std::size_t i = from; i < calls.size(); ++i)
            n += calls[i].plugin == pl(plugin) ? 1 : 0;
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

void settleLoop(int ms = 200)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}
} // namespace

// ---- guardHiddenEditor: lo legítimo no se toca ----------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws235 guard: a floating editor of the same plugin is left alone",
                 "[ws235][widget][guard]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(2));
    r.rack->pluginScreen()->floatEditor(true);
    REQUIRE(r.rack->floatingEditors().contains(pl(2)));
    r.rack->showPluginScreen(false);
    const auto mark = r.engine->editorCalls().size();
    r.rack->toggleFloatingEditor(pl(1)); // cualquier cambio del motor despierta a la defensa
    settleLoop();
    CHECK(r.count(Kind::Hide, 2, mark) == 0);
    CHECK(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible);
    CHECK(r.rack->floatingEditors().contains(pl(2)));
}

TEST_CASE_METHOD(JuceFixture, "ws235 guard: an embedded editor with the screen in view is left alone",
                 "[ws235][widget][guard]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(2));
    REQUIRE(r.rack->pluginScreen()->editorDocked());
    const auto mark = r.engine->editorCalls().size();
    r.engine->setEditorNaturalSize(pl(2), 640, 540); // un cambio de estado del motor con la pantalla a la vista
    r.rack->pluginScreen()->guardHiddenEditor();
    r.rack->pluginScreen()->guardHiddenEditor();
    settleLoop();
    CHECK(r.count(Kind::Hide, 2, mark) == 0);
    CHECK(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible);
}

TEST_CASE_METHOD(JuceFixture, "ws235 guard: the entry transition (engine publishes visible, then the screen shows)",
                 "[ws235][widget][guard]")
{
    Rig r;
    r.engine->setDeferEditorHide(true);
    r.rack->showPluginScreen(true, pl(2));
    r.rack->showPluginScreen(false); // el motor aún publica «visible» (estado viejo) con la pantalla oculta
    REQUIRE(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible);
    const int hidesBefore = r.count(Kind::Hide, 2);
    r.rack->pluginScreen()->guardHiddenEditor(); // la orden de ocultar ya va en camino: no se repite
    CHECK(r.count(Kind::Hide, 2) == hidesBefore);
    r.engine->completeDeferredEditorHides();
    r.engine->setDeferEditorHide(false);
    const auto mark = r.engine->editorCalls().size();
    r.rack->showPluginScreen(true, pl(2)); // entra de nuevo: la defensa no actúa sobre una pantalla a la vista
    r.rack->pluginScreen()->guardHiddenEditor();
    settleLoop();
    CHECK(r.count(Kind::Hide, 2, mark) == 0);
    CHECK(r.rack->pluginScreen()->editorDocked());
}

#if defined(_WIN32)
namespace
{
constexpr std::uint64_t kAppHwnd = 0x1234;
constexpr std::int64_t kHandle = 4242;

struct NullWindows final : OwnedWindows
{
    int release(void*) override
    {
        return 0;
    }
    Recovery recover(void*) override
    {
        return {};
    }
    [[nodiscard]] int held() const override
    {
        return 0;
    }
    void forget() override
    {
    }
    [[nodiscard]] std::vector<std::uint64_t> heldHandles() const override
    {
        return {};
    }
};
} // namespace

// Un editor incrustado con otra dueña publicada (lo abrió otro cliente/ventana) no se cierra; el nuestro sí.
TEST_CASE_METHOD(JuceFixture, "ws235 guard: an embedded editor owned by another window is not ours",
                 "[ws235][widget][guard]")
{
    for (const bool ours : {false, true})
    {
        auto engine = std::make_unique<MockEngine>(session(), EditionLimits::unlimited());
        engine->setHasEditor(pl(2), true);
        engine->setEditorNaturalSize(pl(2), 600, 536);
        engine->setEditorOwnerSupport(true);
        engine->setEditorHandleOnOpen(kHandle);
        EditorOwnership ownership(*engine, std::make_shared<NullWindows>());
        ownership.setAppWindowProvider([] { return reinterpret_cast<void*>(static_cast<std::uintptr_t>(kAppHwnd)); });
        juce::Component root;
        PluginScreen view(*engine);
        root.addAndMakeVisible(view);
        root.setBounds(100, 50, 1280, 800);
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setBounds(0, 0, root.getWidth(), root.getHeight());
        view.setForegroundRequests(false);
        view.setEditorOwnership(&ownership);
        engine->setListener([&](const RackChange&) { view.refresh(); });
        view.showPlugin(pl(2), true);
        REQUIRE(view.editorDocked());
        view.releaseEditor();
        view.setVisible(false);
        view.guardHiddenEditor(); // la defensa observa el estado Hidden (como en la app, con cada cambio del motor)
        REQUIRE(engine->pluginDetail(pl(2)).editor == EditorStatus::Hidden);
        // Alguien muestra el editor del hueco con la pantalla oculta; la dueña es la app o es otra ventana
        EditorPlacement hueco;
        hueco.frame = EditorFrame::None;
        hueco.x = 10;
        hueco.y = 10;
        hueco.width = 300;
        hueco.height = 200;
        EditorFocus focus;
        focus.ownerWindow = ours ? kAppHwnd : 0x9999;
        const int before = static_cast<int>(engine->editorCalls().size());
        REQUIRE(engine->showEditorAt(pl(2), hueco, focus) == CommandResult::Ok);
        REQUIRE(engine->pluginDetail(pl(2)).placement.owner == focus.ownerWindow);
        view.guardHiddenEditor();
        int hides = 0;
        for (std::size_t i = static_cast<std::size_t>(before); i < engine->editorCalls().size(); ++i)
            hides += engine->editorCalls()[i].kind == Kind::Hide ? 1 : 0;
        INFO((ours ? "dueña: la app" : "dueña: otra ventana"));
        CHECK(hides == (ours ? 1 : 0));
    }
}

#endif // _WIN32: la dueña de la ventana sólo existe en Windows

// ---- reanudar al volver el Rack: una sola orden ---------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws235 resume: the Rack coming back reopens the editor with one order",
                 "[ws235][widget][resume]")
{
    for (const bool deferred : {false, true})
    {
        Rig r;
        r.engine->setDeferEditorHide(deferred);
        r.rack->showPluginScreen(true, pl(2));
        REQUIRE(r.rack->pluginScreen()->editorDocked());
        r.rack->setVisible(false); // el Rack se oculta (se perdió la conexión)
        if (deferred)
        {
            r.engine->completeDeferredEditorHides();
            r.engine->setDeferEditorHide(false);
        }
        const auto mark = r.engine->editorCalls().size();
        r.rack->setVisible(true);
        settleLoop(300);
        INFO((deferred ? "respuesta del hide diferida" : "respuesta del hide inmediata"));
        const int opens = r.count(Kind::Open, 2, mark);
        const int shows = r.count(Kind::Show, 2, mark);
        CHECK(opens + shows == 1);
        CHECK(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws235 resume: coming back while the old state still says visible sends one order",
                 "[ws235][widget][resume]")
{
    Rig r;
    r.engine->setDeferEditorHide(true);
    r.rack->showPluginScreen(true, pl(2));
    r.rack->setVisible(false);
    REQUIRE(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible); // el motor aún no contestó al hide
    const auto mark = r.engine->editorCalls().size();
    r.rack->setVisible(true);
    settleLoop(300);
    // EXACTAMENTE una orden de apertura y la carátula queda en el hueco
    CHECK(r.count(Kind::Open, 2, mark) == 1);
    CHECK(r.count(Kind::Show, 2, mark) == 0);
    CHECK(r.rack->pluginScreen()->editorDocked());
    CHECK(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible);
}

// Tras pasar a flotante, el editor incrustado ya no es nuestro: la defensa no toca uno que abra otro después.
TEST_CASE_METHOD(JuceFixture, "ws235 guard: after going floating the embedded editor is no longer ours",
                 "[ws235][widget][guard]")
{
    Rig r;
    r.rack->showPluginScreen(true, pl(2));
    REQUIRE(r.rack->pluginScreen()->editorDocked()); // marcado como nuestro
    r.rack->pluginScreen()->floatEditor(true);
    REQUIRE(r.rack->floatingEditors().contains(pl(2)));
    r.rack->showPluginScreen(false);
    REQUIRE(r.rack->floatingEditors().close(pl(2))); // la ventana flotante se cierra (la X)
    r.rack->pluginScreen()->guardHiddenEditor();
    EditorPlacement hueco;
    hueco.frame = EditorFrame::None;
    hueco.x = 10;
    hueco.y = 10;
    hueco.width = 300;
    hueco.height = 200;
    REQUIRE(r.engine->openEditor(pl(2), hueco, EditorFocus{}) == CommandResult::Ok); // lo abre otro
    const auto mark = r.engine->editorCalls().size();
    r.rack->pluginScreen()->guardHiddenEditor();
    settleLoop();
    CHECK(r.count(Kind::Hide, 2, mark) == 0);
    CHECK(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible);
}

// ---- reentrada en el mismo plugin partiendo del estado viejo --------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws235 stale: re-entering the same plugin with the old state still visible",
                 "[ws235][widget][stale]")
{
    Rig r;
    r.engine->setDeferEditorHide(true);
    r.rack->showPluginScreen(true, pl(2));
    r.rack->showPluginScreen(false);
    REQUIRE(r.engine->pluginDetail(pl(2)).editor == EditorStatus::Visible); // estado viejo: el hide sin contestar
    const auto mark = r.engine->editorCalls().size();
    r.rack->showPluginScreen(true, pl(2)); // SIN completar la respuesta del hide
    settleLoop(300);
    INFO("órdenes del plugin 2 al reentrar: open " << r.count(Kind::Open, 2, mark) << ", show "
                                                   << r.count(Kind::Show, 2, mark) << ", hide "
                                                   << r.count(Kind::Hide, 2, mark));
    CHECK(r.count(Kind::Open, 2, mark) == 1); // una sola apertura
    CHECK(r.count(Kind::Show, 2, mark) == 0);
    CHECK(r.count(Kind::Hide, 2, mark) == 0);
}
