// WS-242: avisos del sistema de EditorWindowSync (macOS) en la pantalla de plugin. Widgets JUCE SIN ventana sobre
// MockEngine y un doble de EditorWindowSync que guarda el manejador y dice si el editor quedó en otro Space. Comprueba
// que la pantalla se apunta y se desapunta, que «el editor se quedó en otro Space» reenvía `editor.show` con el mismo
// hueco y que nada más lo hace; y que la interfaz por defecto (Windows, Linux) no avisa ni cambia nada. Nombres de
// TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/EditorWindowSync.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> demoEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

/// Doble: guarda el manejador de avisos y responde lo que se le diga a «¿editor en otro Space?».
struct EventSpy final : EditorWindowSync
{
    bool placeBelow(std::int64_t, void*) override
    {
        ++places;
        return true;
    }
    void setEventHandler(EventHandler h) override
    {
        handler = std::move(h);
        ++handlerChanges;
    }
    bool editorOffActiveSpace(std::int64_t editorWindow, void*) override
    {
        ++spaceQueries;
        lastEditor = editorWindow;
        return offSpace;
    }
    void fire(SystemEvent event) const
    {
        if (handler)
            handler(event);
    }
    EventHandler handler;
    int handlerChanges = 0;
    int places = 0;
    int spaceQueries = 0;
    std::int64_t lastEditor = 0;
    bool offSpace = false;
};

/// Sólo lo obligatorio: lo que hereda Windows (y Linux) de la interfaz.
struct PlainSync final : EditorWindowSync
{
    bool placeBelow(std::int64_t, void*) override
    {
        return true;
    }
};

constexpr std::int64_t kHandle = 4343;

struct Screen
{
    explicit Screen(std::uint32_t plugin)
        : engine(demoEngine()), view(std::make_unique<PluginScreen>(*engine)), spy(std::make_shared<EventSpy>())
    {
        engine->setEditorHandleOnOpen(kHandle);
        root.addAndMakeVisible(*view);
        root.setBounds(100, 50, 1280, 800);
        view->setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view->setBounds(0, 0, root.getWidth(), root.getHeight());
        engine->setListener(
            [this](const RackChange&)
            {
                if (view != nullptr) // nulo mientras se destruye (reset)
                    view->refresh();
            });
        view->setWindowSync(spy);
        view->showPlugin(PluginId{plugin}, true);
    }
    int shows() const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == MockEngine::EditorCall::Kind::Show ? 1 : 0;
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    juce::Component root;
    std::unique_ptr<PluginScreen> view;
    std::shared_ptr<EventSpy> spy;
};

using Event = EditorWindowSync::SystemEvent;
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws242 widget: la pantalla se apunta a los avisos y se desapunta", "[ws242][widget]")
{
    Screen s(3);
    REQUIRE(s.spy->handler); // apuntada al poner la sincronización
    auto other = std::make_shared<EventSpy>();
    s.view->setWindowSync(other);
    CHECK_FALSE(s.spy->handler); // la anterior queda sin manejador
    REQUIRE(other->handler);
    s.view->setWindowSync(other); // la misma otra vez: sigue apuntada
    CHECK(other->handler);
    s.root.removeChildComponent(s.view.get());
    s.view.reset();
    CHECK_FALSE(other->handler);      // al destruirse se desapunta
    other->fire(Event::SpaceChanged); // y un aviso tardío no hace nada
}

TEST_CASE_METHOD(JuceFixture, "ws242 widget: editor en otro Space reenvia editor.show con el mismo hueco",
                 "[ws242][widget]")
{
    Screen s(3);
    REQUIRE(s.view->editorDocked());
    s.view->flushFollow();
    const int before = s.shows();
    const auto placement = s.view->editorPlacement();
    s.spy->offSpace = true;
    s.spy->fire(Event::SpaceChanged);
    CHECK(s.spy->lastEditor == kHandle);
    s.view->flushFollow(); // lo que haría el temporizador de 16 ms
    REQUIRE(s.shows() == before + 1);
    const auto& call = s.engine->editorCalls().back();
    CHECK(call.placement.x == placement.x);
    CHECK(call.placement.y == placement.y);
    CHECK(call.placement.width == placement.width);
    CHECK(call.placement.height == placement.height);
    CHECK_FALSE(call.placement.fullscreen);
    CHECK_FALSE(call.focus.bringToFront); // nunca pide el primer plano
}

TEST_CASE_METHOD(JuceFixture, "ws242 widget: sin editor fuera del Space ningun aviso reenvia nada", "[ws242][widget]")
{
    Screen s(3);
    REQUIRE(s.view->editorDocked());
    s.view->flushFollow();
    const int before = s.shows();
    s.spy->fire(Event::SpaceChanged); // el editor está en el Space activo
    s.spy->fire(Event::Reordered);
    s.view->flushFollow();
    CHECK(s.shows() == before);
    s.spy->offSpace = true;
    const int queries = s.spy->spaceQueries;
    s.spy->fire(Event::Reordered); // un aviso de orden no pregunta por el Space
    s.view->flushFollow();
    CHECK(s.spy->spaceQueries == queries);
    CHECK(s.shows() == before);
    s.view->releaseEditor(); // «Volver»: ya no hay editor que traer
    s.spy->fire(Event::SpaceChanged);
    s.view->flushFollow();
    CHECK(s.shows() == before);
}

TEST_CASE("ws242: la interfaz por defecto no avisa ni oculta nada (Windows y Linux sin cambios)", "[ws242]")
{
    PlainSync sync;
    bool called = false;
    sync.setEventHandler([&](EditorWindowSync::SystemEvent) { called = true; });
    CHECK_FALSE(called);
    int dummy = 0;
    CHECK_FALSE(sync.appConcealed(&dummy));
    CHECK_FALSE(sync.editorOffActiveSpace(kHandle, &dummy));
}
