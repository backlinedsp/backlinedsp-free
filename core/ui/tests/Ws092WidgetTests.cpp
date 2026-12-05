// WS-092: editor nativo del plugin por defecto en la pantalla de plugin (incrustado en el hueco, sin marco, siguiendo a
// la ventana). Widgets JUCE SIN ventana (nada en el escritorio) sobre MockEngine, que registra las órdenes editor.*
// tal como las vería el motor, y un doble de EditorWindowSync que registra el orden Z. Los casos contra el motor real
// están en Ws092RealTests.cpp. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "WaitUntil.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/EditorWindowSync.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <vector>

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

/// Doble de la colocación del orden Z: anota cada llamada y su handle.
struct SyncSpy final : EditorWindowSync
{
    bool placeBelow(std::int64_t editorWindow, void* appWindow) override
    {
        calls.push_back(editorWindow);
        lastApp = appWindow;
        return true;
    }
    std::vector<std::int64_t> calls;
    void* lastApp = nullptr;
};

/// Restablece el tamaño de texto global al salir (es estado de proceso).
struct TextScaleGuard
{
    TextScaleGuard() : saved(currentTextScale())
    {
    }
    ~TextScaleGuard()
    {
        setCurrentTextScale(saved);
    }
    TextScale saved;
};

constexpr std::int64_t kHandle = 4242;

struct Screen
{
    /// `gesture`: la entrada nace de un gesto del usuario (WS-113: el editor se abre solo al entrar, sin preferencia).
    explicit Screen(std::uint32_t plugin, Density d = Density::Normal, bool gesture = true)
        : engine(demoEngine()), view(*engine), spy(std::make_shared<SyncSpy>())
    {
        engine->setEditorHandleOnOpen(kHandle);
        root.addAndMakeVisible(view);
        root.setBounds(100, 50, 1280, d == Density::Touch ? 900 : 800);
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setBounds(0, 0, root.getWidth(), root.getHeight());
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.onClose = [this] { ++closed; };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.setWindowSync(spy);
        view.showPlugin(PluginId{plugin}, gesture);
    }
    int count(MockEngine::EditorCall::Kind kind) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind ? 1 : 0;
        return n;
    }
    int shows() const
    {
        return count(MockEngine::EditorCall::Kind::Show);
    }
    std::unique_ptr<MockEngine> engine;
    juce::Component root;
    PluginScreen view;
    std::shared_ptr<SyncSpy> spy;
    int closed = 0;
    juce::String status;
};

using Kind = MockEngine::EditorCall::Kind;
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws092 widget: el hueco del editor es el cuerpo, sin marco ni pantalla completa",
                 "[ws092][widget]")
{
    TextScaleGuard guard;
    for (const auto d : {Density::Normal, Density::Touch})
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        {
            setCurrentTextScale(scale);
            Screen s(3, d);
            INFO("densidad " << densityName(d) << ", texto " << static_cast<int>(scale));
            const auto p = s.view.editorPlacement();
            const auto body = s.view.bodyBounds();
            const auto topLeft = s.view.localPointToGlobal(body.getPosition());
            CHECK(p.frame == EditorFrame::None);
            CHECK_FALSE(p.fullscreen);
            CHECK(p.x == topLeft.x);
            CHECK(p.y == topLeft.y);
            CHECK(p.width == body.getWidth());
            CHECK(p.height == body.getHeight());
            CHECK(p.width > 0);
            CHECK(p.height > 0);
            // El hueco queda bajo la barra y bajo la franja de identidad: nunca las tapa
            CHECK(body.getY() >= s.view.headerBounds().getBottom());
            CHECK(body.getY() >= s.view.stripBounds().getBottom());
        }
}

TEST_CASE_METHOD(JuceFixture, "ws092 widget: al entrar se abre solo el editor, una vez, con foco si fue un gesto",
                 "[ws092][widget]")
{
    Screen s(3);
    REQUIRE(s.view.state().hasEditor);
    REQUIRE(s.count(Kind::Open) == 1);
    const auto& call = s.engine->editorCalls().front();
    CHECK(call.plugin == PluginId{3});
    CHECK(call.placement.frame == EditorFrame::None);
    CHECK_FALSE(call.placement.fullscreen);
    CHECK(call.placement.width == s.view.bodyBounds().getWidth());
    CHECK(call.focus.bringToFront); // nació de un gesto
    CHECK(s.view.showsEditorMarker());
    CHECK(s.view.editorBodyActive());
    CHECK(s.view.editorWanted());
    CHECK(s.view.editorDocked());
    CHECK(s.engine->pluginDetail(PluginId{3}).placement.frame == "none");
    // Más refrescos y cambios de estado no reabren nada
    s.view.refresh();
    s.view.refresh();
    s.engine->setParam({PluginId{3}, ParamId{1001}}, 0.3f);
    CHECK(s.count(Kind::Open) == 1);

    // Restaurar sesión o reabrir por un cambio de estado no es un gesto: nunca pide el primer plano
    Screen quiet(3, Density::Normal, false);
    REQUIRE(quiet.count(Kind::Open) == 1);
    CHECK_FALSE(quiet.engine->editorCalls().front().focus.bringToFront);
}

TEST_CASE_METHOD(JuceFixture, "ws092 widget: sin editor propio solo hay UI generica y ningun aviso de error",
                 "[ws092][widget]")
{
    Screen s(4);
    REQUIRE_FALSE(s.view.state().hasEditor);
    CHECK(s.engine->editorCalls().empty());
    CHECK_FALSE(s.view.editorBodyActive());
    CHECK_FALSE(s.view.editorWanted());
    CHECK(s.view.bannerText().isEmpty());
    CHECK(s.view.bannerBounds().isEmpty());
    CHECK(s.view.noEditorChip().isVisible());
    CHECK(s.view.paramList().controlCount() > 0);
}

TEST_CASE_METHOD(JuceFixture, "ws092 widget: si el motor rechaza abrir el editor se ve la generica y un aviso",
                 "[ws092][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = demoEngine();
        engine->setRejectEditorOpen(PluginId{3}, "No se pudo crear el editor de pl3");
        PluginScreen view(*engine);
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, 900);
        engine->setListener([&](const RackChange&) { view.refresh(); });
        view.showPlugin(PluginId{3});
        INFO("densidad " << densityName(d));
        int opens = 0;
        for (const auto& c : engine->editorCalls())
            opens += c.kind == Kind::Open ? 1 : 0;
        CHECK(opens == 1);
        CHECK_FALSE(view.editorBodyActive());
        CHECK_FALSE(view.editorPending());
        CHECK_FALSE(view.showsEditorMarker());
        CHECK(view.bannerText().contains("No se pudo crear el editor de pl3"));
        CHECK(view.bannerText().contains("interfaz gen"));
        CHECK(view.bannerBounds().getHeight() >= minTouchTarget(d));
        CHECK(view.paramList().controlCount() > 0);
        view.refresh();
        CHECK(engine->editorCalls().size() == 1); // no reintenta solo
    }
}

TEST_CASE_METHOD(JuceFixture, "ws092 widget: con los botones de slot el editor sigue al plugin nuevo",
                 "[ws092][widget]")
{
    Screen s(3);
    s.engine->setHasEditor(PluginId{4}, true);
    REQUIRE(s.count(Kind::Open) == 1);
    REQUIRE(s.view.goNext());
    const auto& calls = s.engine->editorCalls();
    REQUIRE(calls.size() == 3);
    CHECK(calls[1].kind == Kind::Hide);
    CHECK(calls[1].plugin == PluginId{3});
    CHECK(calls[2].kind == Kind::Open);
    CHECK(calls[2].plugin == PluginId{4});
    CHECK(calls[2].placement.frame == EditorFrame::None);
    CHECK(calls[2].focus.bringToFront); // ◀ ▶ es un gesto
    CHECK(s.view.editorBodyActive());
    // Un plugin sin editor: se oculta el anterior y queda la genérica sin aviso
    s.engine->setHasEditor(PluginId{5}, false);
    REQUIRE(s.view.goNext());
    CHECK(s.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Hidden);
    CHECK_FALSE(s.view.editorBodyActive());
    CHECK(s.view.bannerText().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws092 widget: mover la ventana reenvia editor.show coalescido y un envio final",
                 "[ws092][widget][follow]")
{
    Screen s(3);
    REQUIRE(s.shows() == 0);
    const auto first = s.view.editorPlacement();
    for (int i = 1; i <= 12; ++i) // arrastre: muchos cambios dentro del mismo fotograma
        s.root.setTopLeftPosition(100 + 7 * i, 50 + 3 * i);
    CHECK(s.view.followPending());
    CHECK(s.shows() == 0); // nada sale hasta que vence el temporizador
    s.view.flushFollow();
    REQUIRE(s.shows() == 1); // N cambios, un solo envío
    const auto& call = s.engine->editorCalls().back();
    CHECK(call.withPlacement);
    CHECK_FALSE(call.placement.fullscreen);
    CHECK_FALSE(call.focus.bringToFront); // colocar la ventana nunca pide el primer plano
    CHECK(call.placement.x == first.x + 7 * 12);
    CHECK(call.placement.y == first.y + 3 * 12);
    CHECK(call.placement.width == first.width);
    CHECK_FALSE(s.view.followPending());
    s.view.flushFollow();
    CHECK(s.shows() == 1); // el hueco no cambió: nada que repetir
    // Soltar: el último cambio también sale
    s.root.setTopLeftPosition(300, 120);
    s.view.flushFollow();
    CHECK(s.shows() == 2);
    CHECK(s.engine->editorCalls().back().placement.x == s.view.editorPlacement().x);
    // Cambiar el tamaño de la ventana cambia el hueco
    s.root.setSize(1100, 760);
    s.view.setSize(1100, 760);
    s.view.flushFollow();
    CHECK(s.shows() == 3);
    CHECK(s.engine->editorCalls().back().placement.width == s.view.bodyBounds().getWidth());
    CHECK(s.engine->editorCalls().back().placement.height == s.view.bodyBounds().getHeight());
}

TEST_CASE_METHOD(JuceFixture, "ws092 widget: el temporizador de 16 ms coalesce los envios sin llamar a mano",
                 "[ws092][widget][follow]")
{
    Screen s(3);
    for (int i = 1; i <= 20; ++i)
        s.root.setTopLeftPosition(100 + 5 * i, 50);
    CHECK(s.shows() == 0);
    // WS-106: se bombea el bucle hasta que el temporizador (16 ms) envia, con plazo generoso: bajo carga puede no
    // disparar en 120 ms. Luego se deja correr un rato mas para comprobar que no hay un segundo envio.
    const auto fired = backlinedsp::testing::waitUntil(
        [&] { return s.shows() >= 1; }, [] { juce::MessageManager::getInstance()->runDispatchLoopUntil(5); },
        backlinedsp::testing::kDefaultWaitTimeout, "el temporizador de seguimiento envia editor.show");
    REQUIRE(fired.ok);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(100); // varios periodos de 16 ms
    CHECK(s.shows() == 1);
    CHECK_FALSE(s.view.followPending());
    CHECK(s.engine->editorCalls().back().placement.x == s.view.editorPlacement().x);
}

TEST_CASE_METHOD(JuceFixture, "ws092 widget: salir, volver, minimizar y restaurar ocultan y muestran el editor",
                 "[ws092][widget][follow]")
{
    {
        Screen s(3);
        s.view.windowMinimised(true);
        REQUIRE(s.count(Kind::Hide) == 1);
        CHECK(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
        CHECK(s.view.editorBodyActive()); // sigue siendo el hueco del editor: no parpadea la genérica
        s.view.windowMinimised(true);
        CHECK(s.count(Kind::Hide) == 1); // idempotente
        s.view.windowMinimised(false);
        REQUIRE(s.shows() == 1);
        const auto& call = s.engine->editorCalls().back();
        CHECK(call.withPlacement);
        CHECK(call.placement.width == s.view.bodyBounds().getWidth());
        CHECK_FALSE(call.placement.fullscreen);
        CHECK(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    }
    {
        Screen s(3); // «Volver»
        s.view.backButton().onClick();
        CHECK(s.closed == 1);
        CHECK(s.count(Kind::Hide) == 1);
        CHECK_FALSE(s.view.editorWanted());
    }
    {
        Screen s(3); // la vista que aloja la pantalla cambia de pantalla
        s.view.releaseEditor();
        CHECK(s.count(Kind::Hide) == 1);
        CHECK(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    }
    {
        Screen s(3); // cerrar la ventana de la app: el nivel superior se oculta
        s.root.setVisible(false);
        s.view.windowMinimised(true);
        CHECK(s.count(Kind::Hide) == 1);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws092 widget: el orden Z se coloca con el handle de result.window tras open y show",
                 "[ws092][widget][z]")
{
    Screen s(3);
    REQUIRE_FALSE(s.spy->calls.empty());
    for (const auto handle : s.spy->calls)
        CHECK(handle == kHandle);
    const auto afterOpen = s.spy->calls.size();
    s.root.setTopLeftPosition(260, 90);
    s.view.flushFollow();
    REQUIRE(s.shows() == 1);
    CHECK(s.spy->calls.size() > afterOpen); // después de cada editor.show
    CHECK(s.spy->calls.back() == kHandle);
    const auto before = s.spy->calls.size();
    CHECK(s.view.syncZOrder()); // al activarse la ventana de la app
    CHECK(s.spy->calls.size() == before + 1);
    // Con el editor oculto (hoja «Parametros») no hay nada que ordenar
    s.view.openParamsSheet();
    CHECK_FALSE(s.view.syncZOrder());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws092 widget: con el editor en el hueco el boton Parametros vive en la barra, fuera del hueco",
                 "[ws092][widget]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Screen s(3, d);
        INFO("densidad " << densityName(d));
        REQUIRE(s.view.editorBodyActive());
        REQUIRE(s.view.paramsButton().isVisible());
        const auto params = s.view.paramsButton().getBounds();
        CHECK(s.view.headerBounds().contains(params));
        CHECK_FALSE(params.intersects(s.view.bodyBounds())); // el editor no la tapa
        CHECK(params.getHeight() >= minTouchTarget(d));
        CHECK(params.getWidth() >= minTouchTarget(d));
        s.view.paramsButton().onClick();
        CHECK(s.count(Kind::Hide) == 1);
        CHECK_FALSE(s.view.editorBodyActive());
        CHECK(s.view.paramList().controlCount() > 0);
        CHECK(s.view.paramsButton().isSelected()); // el mismo boton cierra la hoja
    }
}

namespace
{
struct LibraryRack
{
    LibraryRack() : engine(demoEngine()), rack(*engine, RackViewOptions{Density::Normal, ThemeMode::Dark, false})
    {
        rack.setPluginLibrary(engine.get(), {});
        rack.setSize(1280, 760);
    }
    std::unique_ptr<MockEngine> engine;
    RackView rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws092 widget: anadir un plugin desde la biblioteca entra en su pantalla con el editor",
                 "[ws092][widget][flow]")
{
    LibraryRack r;
    const auto channel = r.engine->state().channels[0].id;
    const int gap = static_cast<int>(r.engine->state().channels[0].slots.size());
    // El plugin nuevo será el siguiente id libre; se le da editor para ver que se abre
    const PluginId next{r.engine->session().nextId.pl};
    r.engine->setHasEditor(next, true);
    r.rack.showPlugins(true, PluginLibraryView::PickTarget{channel, gap});
    REQUIRE(r.rack.pluginsVisible());
    CHECK(r.rack.runAction("plugins:select:3") == "ok");
    CHECK(r.rack.runAction("plugins:pick") == "ok");
    CHECK_FALSE(r.rack.pluginsVisible());
    REQUIRE(r.rack.pluginScreenVisible());
    CHECK(r.rack.pluginScreen()->plugin() == next);
    CHECK_FALSE(r.rack.openOnAddPending());
    bool opened = false;
    for (const auto& c : r.engine->editorCalls())
        opened = opened || (c.kind == Kind::Open && c.plugin == next && c.placement.frame == EditorFrame::None);
    CHECK(opened);
    // Al volver al Rack el editor se oculta
    r.rack.showPluginScreen(false);
    CHECK_FALSE(r.rack.pluginScreenVisible());
    CHECK(r.engine->pluginDetail(next).editor == EditorStatus::Hidden);
}
