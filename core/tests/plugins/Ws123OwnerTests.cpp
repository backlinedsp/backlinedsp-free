// WS-123: la ventana del editor pasa a ser propiedad (owned) de la ventana de la app: `ownerWindow` en editor.open y
// editor.show (HWND como número, sólo la UI local), fijado con la ventana del editor ya creada y aún oculta
// (GWLP_HWNDPARENT, sin WS_EX_APPWINDOW), y `editors.<id>.owner` publicado (lo que dice el SO).
//
// Ventanas: la «app» de prueba es una ventana propia en su PROPIO hilo (Ws123Support.h: para el SO, la relación entre
// hilos une las colas de entrada igual que entre procesos) y los editores son los del TestPlugin; todo en la pantalla
// virtual del host de editores, a la derecha de las pantallas reales. Antes de cada apertura se comprueba el primer
// plano por pid y la inactividad del usuario (WindowTestGate.h); si no se cumple, SKIP con el motivo. Nada se activa
// ni toma el primer plano: «traer al frente» es colocar una ventana propia justo encima de otra propia con
// SetWindowPos(SWP_NOACTIVATE) (moveJustAbove: HWND_TOP no hace nada desde un proceso sin el primer plano; WS-245:
// nunca con una referencia elevada ni TOPMOST, y cada test comprueba que la ventana se movió de verdad), y
// minimizar/restaurar es SW_SHOWMINNOACTIVE/SW_SHOWNOACTIVATE sobre la ventana de prueba propia. Nunca entrada
// simulada. Nombres de TEST_CASE en ASCII (ctest en Windows).
//
// Los casos [risk] miden los riesgos del punto 3 de la tarea (motor bloqueado en main 1,5 s por la carga de un
// TestPlugin, cierre del motor con el editor abierto) e imprimen líneas «[06]» para la evidencia.

#include "Ws123Support.h"

#include "plugins/EditorCommands.h"
#include "plugins/HostedPluginInstance.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginInstance.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using namespace backlinedsp::ws123;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using json = nlohmann::json;

//======================================================================================================================
// Protocolo y órdenes (sin ventanas)
//======================================================================================================================
TEST_CASE("ws123 protocol: editor.open and editor.show carry ownerWindow", "[ws123][nowindow][protocol]")
{
    ErrorInfo error;
    const auto open = parseClientMessage(
        R"({"type":"editor.open","id":1,"data":{"nodeId":"pl2","bounds":{"x":0,"y":0,"width":900,"height":560},"display":0,"fullscreen":false,"frame":"none","ownerWindow":3933470,"focus":{"bringToFront":false,"clientPid":11872}}})",
        error);
    REQUIRE(open.has_value());
    const auto& envelope = std::get<CommandEnvelope>(*open);
    const auto* c = std::get_if<EditorOpen>(&envelope.command);
    REQUIRE(c != nullptr);
    CHECK(c->focus.ownerWindow == 3933470u);
    CHECK(c->focus.clientPid == 11872);

    // Ida y vuelta, plano en `data` (como `window` en el result).
    const auto text = serialize(ClientMessage{envelope});
    CHECK(json::parse(text)["data"]["ownerWindow"] == 3933470u);
    const auto again = parseClientMessage(text, error);
    REQUIRE(again.has_value());
    CHECK(std::get<EditorOpen>(std::get<CommandEnvelope>(*again).command).focus.ownerWindow == 3933470u);

    // Un handle de 64 bits también cabe.
    const auto wide = parseClientMessage(
        R"({"type":"editor.open","id":2,"data":{"nodeId":"pl2","ownerWindow":18446744073709551000}})", error);
    REQUIRE(wide.has_value());
    CHECK(std::get<EditorOpen>(std::get<CommandEnvelope>(*wide).command).focus.ownerWindow == 18446744073709551000ull);

    // Cliente anterior (sin ownerWindow): 0 y no se escribe.
    const auto plain = parseClientMessage(R"({"type":"editor.open","id":3,"data":{"nodeId":"pl2"}})", error);
    REQUIRE(plain.has_value());
    const auto& plainEnvelope = std::get<CommandEnvelope>(*plain);
    CHECK(std::get<EditorOpen>(plainEnvelope.command).focus.ownerWindow == 0u);
    CHECK_FALSE(json::parse(serialize(ClientMessage{plainEnvelope}))["data"].contains("ownerWindow"));

    // editor.show: con y sin colocación.
    const auto show =
        parseClientMessage(R"({"type":"editor.show","id":4,"data":{"nodeId":"pl2","ownerWindow":77}})", error);
    REQUIRE(show.has_value());
    const auto& showEnvelope = std::get<CommandEnvelope>(*show);
    const auto* s = std::get_if<EditorShow>(&showEnvelope.command);
    REQUIRE(s != nullptr);
    CHECK(s->focus.ownerWindow == 77u);
    CHECK_FALSE(s->placement.has_value()); // ownerWindow no es colocación: no recoloca
    CHECK(json::parse(serialize(ClientMessage{showEnvelope}))["data"]["ownerWindow"] == 77u);
    const auto placed = parseClientMessage(
        R"({"type":"editor.show","id":5,"data":{"nodeId":"pl2","bounds":{"x":1,"y":2,"width":300,"height":200},"ownerWindow":78}})",
        error);
    REQUIRE(placed.has_value());
    const auto* p = std::get_if<EditorShow>(&std::get<CommandEnvelope>(*placed).command);
    REQUIRE(p != nullptr);
    CHECK(p->focus.ownerWindow == 78u);
    CHECK(p->placement.has_value());

    // Valores no válidos: protocol.badMessage.
    for (const auto* bad : {R"({"type":"editor.open","id":6,"data":{"nodeId":"pl2","ownerWindow":-1}})",
                            R"({"type":"editor.open","id":7,"data":{"nodeId":"pl2","ownerWindow":"0x3C051E"}})",
                            R"({"type":"editor.show","id":8,"data":{"nodeId":"pl2","ownerWindow":1.5}})"})
    {
        INFO(bad);
        ErrorInfo badError;
        CHECK_FALSE(parseClientMessage(bad, badError).has_value());
        CHECK(badError.code == ErrorCode::ProtocolBadMessage);
    }
    // null vale como ausente
    const auto nullOwner =
        parseClientMessage(R"({"type":"editor.open","id":9,"data":{"nodeId":"pl2","ownerWindow":null}})", error);
    REQUIRE(nullOwner.has_value());
    CHECK(std::get<EditorOpen>(std::get<CommandEnvelope>(*nullOwner).command).focus.ownerWindow == 0u);
}

namespace
{
/// Host de editores falso: recuerda la última petición de foco de open/show/showAt.
struct RecordingHost final : PluginEditorHost
{
    EditorShowResult open(PluginId, const EditorPlacement&, const EditorFocus& focus) override
    {
        last = focus;
        ++calls;
        return {true, false};
    }
    EditorShowResult show(PluginId, const EditorFocus& focus) override
    {
        last = focus;
        ++calls;
        return {true, false};
    }
    EditorShowResult showAt(PluginId, const EditorPlacement&, const EditorFocus& focus) override
    {
        last = focus;
        ++calls;
        return {true, false};
    }
    void hide(PluginId) override
    {
    }
    void close(PluginId) override
    {
    }
    void closeAll() override
    {
    }
    EditorVisibility visibility(PluginId) const override
    {
        return EditorVisibility::Visible;
    }
    void setListener(EditorListener*) override
    {
    }

    EditorFocus last;
    int calls = 0;
};
} // namespace

TEST_CASE("ws123 commands: ownerWindow is applied only for the local UI", "[ws123][nowindow]")
{
    RecordingHost host;
    EditorCommandContext context;
    context.nodeExists = [](PluginId) { return true; };
    context.hasEditor = [](PluginId) { return true; };

    EditorOpen open;
    open.nodeId = PluginId{1};
    open.focus.ownerWindow = 4242;
    EditorShow show;
    show.nodeId = PluginId{1};
    show.focus.ownerWindow = 4343;
    EditorShow showAt = show;
    showAt.placement = EditorPlacement{};

    // Cliente remoto (o motor sin UI local): se ignora, la orden se aplica igual.
    context.ownerAllowed = false;
    for (const Command& command : {Command{open}, Command{show}, Command{showAt}})
    {
        const auto outcome = applyEditorCommand(host, command, context);
        CHECK(outcome.handled);
        CHECK_FALSE(outcome.error.has_value());
        CHECK(host.last.ownerWindow == 0u);
    }
    CHECK(host.calls == 3);

    // UI local: llega tal cual.
    context.ownerAllowed = true;
    applyEditorCommand(host, Command{open}, context);
    CHECK(host.last.ownerWindow == 4242u);
    applyEditorCommand(host, Command{show}, context);
    CHECK(host.last.ownerWindow == 4343u);
    applyEditorCommand(host, Command{showAt}, context);
    CHECK(host.last.ownerWindow == 4343u);
}

#if defined(_WIN32)
//======================================================================================================================
// Ventanas con el host de editores y el TestPlugin
//======================================================================================================================
namespace
{
void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

struct Events final : EditorListener
{
    void onEditorAction(PluginId, EditorAction) override
    {
    }
    void onEditorChanged(PluginId, EditorVisibility visibility, const EditorPlacement& placement) override
    {
        last = placement;
        lastVisibility = visibility;
        ++count;
    }
    EditorPlacement last;
    EditorVisibility lastVisibility = EditorVisibility::Closed;
    int count = 0;
};

PluginResolver resolverFor(PluginInstance* instance)
{
    return [instance](PluginId id) -> PluginInstance* { return id == PluginId{1} ? instance : nullptr; };
}

std::unique_ptr<JucePluginInstance> loadJuce(int width, int height, bool resizable, bool ignoresScale = false)
{
    test::TestPlugin::Options options;
    options.editorWidth = width;
    options.editorHeight = height;
    options.editorResizable = resizable;
    options.editorPaints = true;
    options.editorIgnoresScale = ignoresScale;
    test::TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    auto* juceInstance = asJucePluginInstance(created.get());
    REQUIRE(juceInstance != nullptr);
    created.release();
    return std::unique_ptr<JucePluginInstance>(juceInstance);
}

/// Disposición en la pantalla virtual (lógica): la app con su hueco, otra ventana propia que la tapa (como VS Code)
/// y el sitio de un flotante a la derecha.
struct Layout
{
    juce::Rectangle<int> app;
    juce::Rectangle<int> hole;
    juce::Rectangle<int> other;
    juce::Point<int> floating;
};

Layout layoutOn(const EditorDisplay& display)
{
    const int x = display.userX + 40;
    const int y = display.userY + 40;
    Layout layout;
    layout.app = {x, y, 1100, 760};
    layout.hole = {x + 40, y + 110, 900, 560};
    layout.other = {x + 260, y + 60, 1100, 760};
    layout.floating = {x + 1180, y + 40};
    return layout;
}

TestAppWindow::Options appOptions(const Layout& layout)
{
    TestAppWindow::Options options;
    options.title = L"ws123 app (dueña)";
    options.label = L"BacklineDSP · ventana de prueba (dueña)";
    options.bounds = physicalOf(layout.app);
    options.hole = physicalOf(layout.hole);
    return options;
}

TestAppWindow::Options otherOptions(const Layout& layout)
{
    TestAppWindow::Options options;
    options.title = L"ws123 otra app";
    options.label = L"Otra aplicación (como VS Code)";
    options.bounds = physicalOf(layout.other);
    options.color = RGB(30, 72, 110);
    return options;
}

EditorPlacement holePlacement(const Layout& layout)
{
    EditorPlacement placement;
    placement.x = layout.hole.getX();
    placement.y = layout.hole.getY();
    placement.width = layout.hole.getWidth();
    placement.height = layout.hole.getHeight();
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    return placement;
}

EditorPlacement floatingPlacement(const Layout& layout)
{
    EditorPlacement placement;
    placement.x = layout.floating.x;
    placement.y = layout.floating.y;
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = EditorFrame::Native;
    placement.fit = EditorFit::None;
    return placement;
}

EditorFocus ownedBy(HWND owner)
{
    EditorFocus focus;
    focus.ownerWindow = handleValue(owner);
    return focus;
}

HWND editorWindow(const JucePluginEditorHost& host)
{
    return static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
}

/// Comprobaciones comunes de un editor con dueño: dueño, estilo, Alt+Tab, encima de la dueña.
void checkOwned(HWND editor, HWND owner)
{
    CHECK(GetWindow(editor, GW_OWNER) == owner);
    CHECK((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_APPWINDOW) == 0);
    CHECK_FALSE(inAltTab(editor));
    CHECK(inAltTab(owner));
    CHECK(isAbove(editor, owner));
    CHECK((GetWindowLongPtrW(editor, GWL_STYLE) & WS_MINIMIZEBOX) == 0); // se minimiza con su dueña
    // El teclado del plugin no se bloquea por tener dueño: la ventana sigue habilitada y activable.
    CHECK(IsWindowEnabled(editor) != 0);
    CHECK((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_NOACTIVATE) == 0);
}
} // namespace

TEST_CASE("ws123 window: an owned editor stays above its owner and hides with it and is out of Alt+Tab",
          "[ws123][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    const auto layout = layoutOn(virtualDisplays()[0]);
    requireWindowsAllowed();
    TestAppWindow app(appOptions(layout));
    TestAppWindow other(otherOptions(layout));
    REQUIRE(outsideRealDesktop(physicalOf(layout.app)));
    REQUIRE(outsideRealDesktop(physicalOf(layout.other)));
    auto plugin = loadJuce(800, 500, true);
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);

    const bool frameless = GENERATE(true, false);
    INFO((frameless ? "sin marco (en el hueco)" : "con marco (flotante)"));
    requireWindowsAllowed();
    const auto placement = frameless ? holePlacement(layout) : floatingPlacement(layout);
    REQUIRE(host.open(PluginId{1}, placement, ownedBy(app.hwnd())).ok);
    juce.runFor(100);
    const HWND editor = editorWindow(host);
    REQUIRE(editor != nullptr);
    RECT editorRect{};
    GetWindowRect(editor, &editorRect);
    CHECK(outsideRealDesktop(editorRect));
    app.watch(editor);

    checkOwned(editor, app.hwnd());
    CHECK(events.last.owner == handleValue(app.hwnd())); // lo publicado
    CHECK(events.lastVisibility == EditorVisibility::Visible);

    // Otra aplicación pasa delante de las dos (como Alt+Tab a VS Code)... Es la preparación de lo que sigue: si no se
    // pudo hacer, se para aquí con lo que hizo el helper (WS-245: si no, la vuelta a la app pasaba sin mover nada).
    {
        const auto covered = bringAbove(other, {app.hwnd(), editor});
        juce.runFor(30);
        INFO("bringAbove(other, {app, editor}): " << covered);
        REQUIRE(isAbove(other.hwnd(), editor));
        REQUIRE(isAbove(other.hwnd(), app.hwnd()));
    }
    // ... y al volver a la app el editor vuelve con ella, encima, sin ocultarse ni volver a mostrarse (sin parpadeo)
    // y sin que nadie lo recoloque (no hay placeBelow).
    const auto beforeRaise = Clock::now();
    {
        const auto raised = bringAbove(app, {other.hwnd()});
        juce.runFor(60);
        INFO("bringAbove(app, {other}): " << raised);
        CHECK(isAbove(editor, app.hwnd()));
        CHECK(isAbove(editor, other.hwnd()));
        CHECK(isAbove(app.hwnd(), other.hwnd()));
        // WS-245: ninguna ventana de prueba pasa a TOPMOST por usar una TOPMOST como referencia.
        CHECK_FALSE(isTopmost(app.hwnd()));
        CHECK_FALSE(isTopmost(other.hwnd()));
        CHECK_FALSE(isTopmost(editor));
    }
    CHECK(app.countEvents(editor, false, beforeRaise) == 0);
    CHECK(app.countEvents(editor, true, beforeRaise) == 0);

    // Minimizar la app (sin activar nada): el SO oculta el editor; el host lo sigue dando por visible.
    app.run([](HWND w) { ShowWindow(w, SW_SHOWMINNOACTIVE); });
    juce.runFor(150);
    CHECK(IsIconic(app.hwnd()) != 0);
    CHECK(IsWindowVisible(editor) == 0);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Visible);
    // Restaurar: vuelve, encima de su dueña, sin activarse.
    app.run([](HWND w) { ShowWindow(w, SW_SHOWNOACTIVATE); });
    juce.runFor(150);
    CHECK(IsIconic(app.hwnd()) == 0);
    CHECK(IsWindowVisible(editor) != 0);
    CHECK(isAbove(editor, app.hwnd()));
    // Nada nuestro tomó el primer plano (el usuario sí puede cambiar de aplicación mientras tanto).
    CHECK(GetForegroundWindow() != editor);
    CHECK(GetForegroundWindow() != app.hwnd());
    CHECK(GetForegroundWindow() != other.hwnd());
    CHECK(app.activateAppCount() == 0); // ni la app recibió activaciones espurias

    host.close(PluginId{1});
    juce.runFor(30);
    const auto left = ownedWindowsOf(app.hwnd());
    INFO("ventanas owned que quedan: " << describeWindows(left));
    CHECK(left.empty());
}

TEST_CASE("ws123 window: without ownerWindow the editor keeps the previous behavior", "[ws123][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    const auto layout = layoutOn(virtualDisplays()[0]);
    TestAppWindow app(appOptions(layout));
    TestAppWindow other(otherOptions(layout));
    auto plugin = loadJuce(800, 500, true);
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);

    requireWindowsAllowed();
    REQUIRE(host.open(PluginId{1}, holePlacement(layout), EditorFocus{false, 0}).ok);
    juce.runFor(100);
    const HWND editor = editorWindow(host);
    REQUIRE(editor != nullptr);
    CHECK(GetWindow(editor, GW_OWNER) == nullptr);
    CHECK((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_APPWINDOW) != 0);
    CHECK(inAltTab(editor)); // dos entradas en Alt+Tab: app y editor (hallazgo)
    CHECK(events.last.owner == 0u);
    // Sin dueño ni placeBelow: otra aplicación delante y vuelta a la app; el editor se queda detrás de la otra, y por
    // tanto de la app (el hallazgo con la beta.5).
    const auto covered = bringAbove(other, {app.hwnd(), editor});
    INFO("bringAbove(other, {app, editor}): " << covered);
    REQUIRE(isAbove(other.hwnd(), editor)); // la preparación se hizo (WS-245)
    const auto raised = bringAbove(app, {other.hwnd()});
    juce.runFor(30);
    INFO("bringAbove(app, {other}): " << raised);
    CHECK(isAbove(app.hwnd(), other.hwnd())); // la vuelta a la app se hizo de verdad
    CHECK(isAbove(app.hwnd(), editor));
    CHECK(isAbove(other.hwnd(), editor));
    CHECK_FALSE(isTopmost(app.hwnd())); // WS-245: ninguna ventana de prueba pasa a TOPMOST
    CHECK_FALSE(isTopmost(other.hwnd()));
    CHECK_FALSE(isTopmost(editor));
    host.close(PluginId{1});
}

TEST_CASE("ws123 window: the owner is applied while hidden and never changed while visible and kept on recreation",
          "[ws123][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    const auto layout = layoutOn(virtualDisplays()[0]);
    TestAppWindow app(appOptions(layout));
    TestAppWindow other(otherOptions(layout));
    Events events;

    SECTION("open and show on an existing window")
    {
        auto plugin = loadJuce(800, 500, true);
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        host.setListener(&events);
        requireWindowsAllowed();
        REQUIRE(host.open(PluginId{1}, holePlacement(layout), EditorFocus{false, 0}).ok);
        const HWND editor = editorWindow(host);
        REQUIRE(editor != nullptr);
        // Visible: un open con dueño no lo cambia (se cierra y se vuelve a abrir).
        REQUIRE(host.open(PluginId{1}, holePlacement(layout), ownedBy(app.hwnd())).ok);
        CHECK(GetWindow(editor, GW_OWNER) == nullptr);
        CHECK(events.last.owner == 0u);
        // Oculta: show con dueño lo fija antes de mostrarla.
        host.hide(PluginId{1});
        REQUIRE(host.show(PluginId{1}, ownedBy(app.hwnd())).ok);
        CHECK(editorWindow(host) == editor); // la misma ventana, sin recrearla
        CHECK(GetWindow(editor, GW_OWNER) == app.hwnd());
        CHECK_FALSE(inAltTab(editor));
        CHECK(events.last.owner == handleValue(app.hwnd()));
        // Visible con otro dueño pedido: no cambia.
        REQUIRE(host.showAt(PluginId{1}, holePlacement(layout), ownedBy(other.hwnd())).ok);
        CHECK(GetWindow(editor, GW_OWNER) == app.hwnd());
        // Una orden sin dueño (MIDI, remoto, snapshot) conserva el que tiene.
        host.hide(PluginId{1});
        REQUIRE(host.show(PluginId{1}, EditorFocus{false, 0}).ok);
        CHECK(GetWindow(editor, GW_OWNER) == app.hwnd());
        // Oculta y showAt con otro dueño: se cambia.
        host.hide(PluginId{1});
        REQUIRE(host.showAt(PluginId{1}, holePlacement(layout), ownedBy(other.hwnd())).ok);
        CHECK(GetWindow(editor, GW_OWNER) == other.hwnd());
        CHECK(events.last.owner == handleValue(other.hwnd()));
        // Nunca una ventana de este hilo que sea ella misma o un ciclo: se ignora.
        host.hide(PluginId{1});
        REQUIRE(host.show(PluginId{1}, ownedBy(editor)).ok);
        CHECK(GetWindow(editor, GW_OWNER) == other.hwnd());
        host.close(PluginId{1});
    }

    SECTION("an invalid handle is ignored")
    {
        auto plugin = loadJuce(800, 500, true);
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        host.setListener(&events);
        requireWindowsAllowed();
        EditorFocus focus;
        focus.ownerWindow = 0x7FFFFFF0; // no es una ventana
        REQUIRE(host.open(PluginId{1}, holePlacement(layout), focus).ok);
        const HWND editor = editorWindow(host);
        REQUIRE(editor != nullptr);
        CHECK(GetWindow(editor, GW_OWNER) == nullptr);
        CHECK((GetWindowLongPtrW(editor, GWL_EXSTYLE) & WS_EX_APPWINDOW) != 0);
        CHECK(events.last.owner == 0u);
        host.close(PluginId{1});
    }

    SECTION("the window recreated without content scale keeps its owner")
    {
        // WS-115: un editor fijo de 1600x1000 que ignora la escala de contenido en un hueco de 900x560: la ventana se
        // recrea sin escala; la nueva nace con el mismo dueño.
        auto plugin = loadJuce(1600, 1000, false, true);
        JucePluginEditorHost host(resolverFor(plugin.get()));
        host.setDisplayProvider(virtualDisplays);
        host.setListener(&events);
        requireWindowsAllowed();
        REQUIRE(host.open(PluginId{1}, holePlacement(layout), ownedBy(app.hwnd())).ok);
        juce.runFor(200);
        INFO("recreaciones " << host.contentScaleRecreations(PluginId{1}));
        CHECK(host.contentScaleRecreations(PluginId{1}) >= 1);
        const HWND editor = editorWindow(host);
        REQUIRE(editor != nullptr);
        CHECK(GetWindow(editor, GW_OWNER) == app.hwnd());
        CHECK_FALSE(inAltTab(editor));
        CHECK(events.last.owner == handleValue(app.hwnd()));
        host.close(PluginId{1});
    }
}

TEST_CASE("ws123 window: destroying the owner leaves the editor alive and without owner", "[ws123][window][risk]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    const auto layout = layoutOn(virtualDisplays()[0]);
    auto app = std::make_unique<TestAppWindow>(appOptions(layout));
    auto plugin = loadJuce(800, 500, true);
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    requireWindowsAllowed();
    const auto owner = app->hwnd();
    REQUIRE(host.open(PluginId{1}, holePlacement(layout), ownedBy(owner)).ok);
    const HWND editor = editorWindow(host);
    REQUIRE(GetWindow(editor, GW_OWNER) == owner);

    // La app muere (o se cierra) con el editor abierto: la ventana del editor es de otro hilo y el SO no la destruye,
    // sólo la deja sin dueño.
    const auto start = Clock::now();
    app->close([&] { juce.runFor(1); });
    app.reset();
    const auto closeMs = msBetween(start, Clock::now());
    juce.runFor(50);
    CHECK(IsWindow(owner) == 0);
    REQUIRE(IsWindow(editor) != 0);
    CHECK(GetWindow(editor, GW_OWNER) == nullptr);
    CHECK(host.visibility(PluginId{1}) == EditorVisibility::Visible);
    // Lo publicado se pone al día en el siguiente cambio (el SO no avisa de la muerte de la dueña).
    host.hide(PluginId{1});
    REQUIRE(host.show(PluginId{1}, EditorFocus{false, 0}).ok);
    CHECK(events.last.owner == 0u);
    std::cout << "[06] ws123 dueña destruida con el editor abierto: cierre de la app " << fixed(closeMs)
              << " ms; editor vivo " << (IsWindow(editor) != 0 ? "sí" : "no") << ", sin dueño "
              << (GetWindow(editor, GW_OWNER) == nullptr ? "sí" : "no") << ", en Alt+Tab ahora "
              << (inAltTab(editor) ? "sí (ventana suelta sin dueño)" : "no") << ", owner publicado "
              << events.last.owner << std::endl;
    host.close(PluginId{1});
    CHECK(IsWindow(editor) == 0);
}

//======================================================================================================================
// Motor real (EngineImpl) con el TestPlugin
//======================================================================================================================
namespace
{
FormatsFactory testPluginFormats(int instantiateDelayMs)
{
    return [instantiateDelayMs]
    {
        test::TestPlugin::Options options;
        options.editorWidth = 800;
        options.editorHeight = 500;
        options.editorResizable = true;
        options.editorPaints = true;
        options.instantiateDelayMs = instantiateDelayMs;
        std::vector<std::unique_ptr<PluginFormat>> list;
        list.push_back(std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, options));
        return list;
    };
}

EditorOpen openCommand(const Layout& layout, HWND owner)
{
    EditorOpen open;
    open.nodeId = PluginId{1};
    open.placement = holePlacement(layout);
    if (owner != nullptr)
        open.focus.ownerWindow = handleValue(owner);
    return open;
}
} // namespace

TEST_CASE("ws123 engine: editors.owner is published and only the local UI can set it", "[ws123][window][engine]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    seedTestPluginCatalog(dataDir.path);
    const auto session = writeSession(dataDir.path, {ws056::testPluginRef()}, "ws123-engine");
    const auto layout = layoutOn(virtualDisplays()[0]);
    TestAppWindow app(appOptions(layout));
    EngineRig rig(juce, session, testPluginFormats(0), virtualDisplays);
    rig.pumpFor(200);

    // Un cliente remoto (la tablet) no puede fijar un dueño: se ignora y el editor se abre igual.
    EngineClient remote;
    REQUIRE(connectClient(remote, rig.started.port, rig.token, ClientKind::Remote, "ws123-remote",
                          [&] { rig.pumpOnce(); }));
    requireWindowsAllowed();
    auto opened = rig.callOn(remote, openCommand(layout, app.hwnd()));
    REQUIRE(opened.ok);
    CHECK(json::parse(opened.data).count("window") == 0); // `window` tampoco es para él
    auto editor = rig.editor("pl1");
    REQUIRE(editor.is_object());
    CHECK(editor["owner"] == 0);
    CHECK(rig.call(EditorClose{PluginId{1}}).ok);
    remote.close();

    // La UI local: `owner` publicado = el HWND de la app, y el SO lo confirma.
    requireWindowsAllowed();
    opened = rig.call(openCommand(layout, app.hwnd()));
    REQUIRE(opened.ok);
    const auto window = handleOf(json::parse(opened.data).value("window", std::uint64_t{0}));
    REQUIRE(window != nullptr);
    editor = rig.editor("pl1");
    REQUIRE(editor.is_object());
    CHECK(editor["owner"].get<std::uint64_t>() == handleValue(app.hwnd()));
    CHECK(editor["window"].get<std::uint64_t>() == handleValue(window)); // WS-134: HWND actual publicado
    CHECK(editor["frame"] == "none");
    CHECK(editor["visibility"] == "visible");
    CHECK(GetWindow(window, GW_OWNER) == app.hwnd());
    CHECK_FALSE(inAltTab(window));
    std::cout << "[04] ws123 motor: editors.pl1 = " << editor.dump() << std::endl;
    CHECK(rig.call(EditorClose{PluginId{1}}).ok);

    // Sin ownerWindow (cliente anterior): owner 0 y la ventana de siempre.
    requireWindowsAllowed();
    opened = rig.call(openCommand(layout, nullptr));
    REQUIRE(opened.ok);
    editor = rig.editor("pl1");
    CHECK(editor["owner"] == 0);
    CHECK(rig.call(EditorClose{PluginId{1}}).ok);
    rig.pumpFor(50);
}

namespace
{
/// Carga un TestPlugin lento (bloquea main del motor ~1,5 s) y mide la app mientras tanto (measureWhileBlocked).
BlockedRun runWhileBlocked(EngineRig& rig, TestAppWindow& app, HWND editor, int slot, std::function<void(HWND)> op,
                           int opDelayMs = 200)
{
    const auto trigger = [&]
    {
        PluginLoad load;
        load.channelId = ChannelId{1};
        load.slot = slot;
        load.ref = ws056::testPluginRef();
        CHECK(rig.call(load).ok);
    };
    auto run = measureWhileBlocked(app, editor, trigger, [&] { rig.pumpOnce(); }, std::move(op), opDelayMs);
    rig.pumpFor(50);
    return run;
}
} // namespace

TEST_CASE("ws123 risk: the app while the engine main thread is blocked 1.5 s by a plugin load", "[ws123][window][risk]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    seedTestPluginCatalog(dataDir.path);
    const auto session = writeSession(dataDir.path, {ws056::testPluginRef()}, "ws123-risk");
    const auto layout = layoutOn(virtualDisplays()[0]);
    TestAppWindow app(appOptions(layout));
    TestAppWindow other(otherOptions(layout));
    const HWND otherWindow = other.hwnd();
    EngineRig rig(juce, session, testPluginFormats(1500), virtualDisplays); // pl1 tarda 1,5 s al arrancar
    rig.pumpFor(300);
    REQUIRE(rig.state()["plugins"]["pl1"]["instance"] == "ready");
    int slot = 1;

    const auto minimize = [](HWND w) { ShowWindow(w, SW_SHOWMINNOACTIVE); };
    const auto restore = [&]
    {
        app.run([](HWND w) { ShowWindow(w, SW_SHOWNOACTIVATE); }, [&] { rig.pumpOnce(); });
        rig.pumpFor(100);
    };
    // «Traer la app al frente» = colocarla justo encima de la otra ventana (ver moveJustAbove); antes, la otra se pone
    // delante de la app y del editor con main libre. WS-245: se comprueba que la otra quedó delante; si no, la subida
    // no tendría nada que subir y la medida sería la de una operación vacía.
    std::string raisedHow; // lo escribe el hilo de la app; se lee después de sincronizar con él (app.run)
    const auto raiseApp = [otherWindow, &raisedHow](HWND w) { raisedHow = moveJustAbove(w, {otherWindow}); };
    const auto coverApp = [&](HWND editor)
    {
        const auto covered = bringAbove(other, {app.hwnd(), editor}, [&] { rig.pumpOnce(); });
        INFO("bringAbove(other, {app, editor}): " << covered);
        CHECK(isAbove(otherWindow, app.hwnd()));
        CHECK(isAbove(otherWindow, editor));
    };

    for (const bool owned : {true, false})
    {
        const std::string mode = owned ? "con dueño" : "sin dueño (como la beta.5)";
        requireWindowsAllowed();
        const auto opened = rig.call(openCommand(layout, owned ? app.hwnd() : nullptr));
        REQUIRE(opened.ok);
        const auto editor = handleOf(json::parse(opened.data).value("window", std::uint64_t{0}));
        REQUIRE(editor != nullptr);
        CHECK((GetWindow(editor, GW_OWNER) == app.hwnd()) == owned);
        rig.pumpFor(100);

        const auto idle = runWhileBlocked(rig, app, editor, slot++, nullptr);
        std::cout << describe(mode + ", la app sólo repinta", idle) << std::endl;
        CHECK(idle.detected);
        CHECK(idle.maxGapMs < 500.0); // repintar y temporizadores no son entrada: la app no se congela

        coverApp(editor);
        raisedHow = "no se ejecutó (no se vio a main del motor ocupado)";
        const auto raised = runWhileBlocked(rig, app, editor, slot++, raiseApp);
        app.run([](HWND) {}, [&] { rig.pumpOnce(); }); // la subida ya terminó en el hilo de la app
        {
            INFO("moveJustAbove(app, {other}) con main del motor ocupado: " << raisedHow);
            CHECK(isAbove(app.hwnd(), otherWindow)); // la subida se hizo de verdad (coverApp dejó la otra delante)
        }
        std::cout << describe(mode + ", la app se trae al frente (encima de otra ventana)", raised) << std::endl;
        CHECK(raised.detected);

        const auto minimized = runWhileBlocked(rig, app, editor, slot++, minimize);
        std::cout << describe(mode + ", la app se minimiza (SW_SHOWMINNOACTIVE)", minimized) << std::endl;
        CHECK(minimized.detected);
        restore();
        CHECK(IsWindowVisible(editor) != 0);
        CHECK(rig.call(EditorClose{PluginId{1}}).ok);
        rig.pumpFor(100);
    }

    // Mitigaciones valoradas (con dueño): WS_EX_NOACTIVATE en el editor (lo que propone la tarea) y que la app suelte
    // la propiedad desde su hilo antes de moverse (lo que haría la UI si el latido del motor falla).
    {
        requireWindowsAllowed();
        const auto opened = rig.call(openCommand(layout, app.hwnd()));
        REQUIRE(opened.ok);
        const auto editor = handleOf(json::parse(opened.data).value("window", std::uint64_t{0}));
        REQUIRE(GetWindow(editor, GW_OWNER) == app.hwnd());
        rig.pumpFor(100);
        const auto exStyle = GetWindowLongPtrW(editor, GWL_EXSTYLE);
        SetWindowLongPtrW(editor, GWL_EXSTYLE, exStyle | WS_EX_NOACTIVATE);
        coverApp(editor);
        const auto noActivate = runWhileBlocked(rig, app, editor, slot++, raiseApp);
        std::cout << describe("con dueño y WS_EX_NOACTIVATE en el editor, la app se trae al frente", noActivate)
                  << std::endl;
        SetWindowLongPtrW(editor, GWL_EXSTYLE, exStyle);
        coverApp(editor);
        const auto detached = runWhileBlocked(rig, app, editor, slot++,
                                              [editor, otherWindow](HWND w)
                                              {
                                                  SetWindowLongPtrW(editor, GWLP_HWNDPARENT, 0);
                                                  moveJustAbove(w, {otherWindow});
                                              });
        std::cout << describe("con dueño; la app suelta la propiedad (GWLP_HWNDPARENT = 0 desde su hilo) y se trae "
                              "al frente",
                              detached)
                  << "; dueño después: " << hexOf(GetWindow(editor, GW_OWNER)) << std::endl;
        CHECK(rig.call(EditorClose{PluginId{1}}).ok);
        rig.pumpFor(100);
    }

    // Al revés: la app ocupada 1,5 s (su hilo no atiende mensajes) mientras el motor mueve, oculta y muestra el editor.
    for (const bool owned : {true, false})
    {
        const std::string mode = owned ? "con dueño" : "sin dueño";
        requireWindowsAllowed();
        const auto opened = rig.call(openCommand(layout, owned ? app.hwnd() : nullptr));
        REQUIRE(opened.ok);
        rig.pumpFor(100);
        std::atomic<bool> busy{false};
        app.post(
            [&busy](HWND)
            {
                busy = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            });
        while (!busy)
            rig.pumpOnce();
        const auto busyAt = Clock::now();
        auto moved = openCommand(layout, nullptr);
        EditorShow move;
        move.nodeId = PluginId{1};
        move.placement = moved.placement;
        move.placement->x += 20;
        auto start = Clock::now();
        CHECK(rig.call(move).ok);
        const double moveMs = msBetween(start, Clock::now());
        start = Clock::now();
        CHECK(rig.call(EditorHide{PluginId{1}}).ok);
        const double hideMs = msBetween(start, Clock::now());
        EditorShow show;
        show.nodeId = PluginId{1};
        start = Clock::now();
        CHECK(rig.call(show).ok);
        const double showMs = msBetween(start, Clock::now());
        const double sinceBusy = msBetween(busyAt, Clock::now());
        app.run([](HWND) {}, [&] { rig.pumpOnce(); }); // espera a que la app vuelva
        std::cout << "[06] ws123 riesgo app ocupada 1,5 s | " << mode << " | el motor mueve el editor (editor.show "
                  << "con bounds) " << fixed(moveMs) << " ms, lo oculta " << fixed(hideMs) << " ms, lo muestra "
                  << fixed(showMs) << " ms (" << fixed(sinceBusy) << " ms desde que la app se ocupó)" << std::endl;
        CHECK(rig.call(EditorClose{PluginId{1}}).ok);
        rig.pumpFor(100);
    }
}

// Oculto (7,5 s): main del motor bloqueado más que el umbral de 5 s con el que Windows da una ventana por colgada.
// ¿Deja el SO de esperar al motor colgado cuando la app se trae al frente, o la app queda congelada todo el bloqueo?
TEST_CASE("ws123 risk: the app while the engine main thread hangs 7 s", "[.][ws123-hang]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    seedTestPluginCatalog(dataDir.path);
    const auto session = writeSession(dataDir.path, {ws056::testPluginRef()}, "ws123-hang");
    const auto layout = layoutOn(virtualDisplays()[0]);
    TestAppWindow app(appOptions(layout));
    TestAppWindow other(otherOptions(layout));
    const HWND otherWindow = other.hwnd();
    EngineRig rig(juce, session, testPluginFormats(7000), virtualDisplays, 20); // pl1 tarda 7 s al arrancar
    rig.pumpFor(300);
    REQUIRE(rig.state()["plugins"]["pl1"]["instance"] == "ready");
    const auto raiseApp = [otherWindow](HWND w) { moveJustAbove(w, {otherWindow}); };
    int slot = 1;
    for (const bool owned : {true, false})
    {
        requireWindowsAllowed();
        const auto opened = rig.call(openCommand(layout, owned ? app.hwnd() : nullptr));
        REQUIRE(opened.ok);
        const auto editor = handleOf(json::parse(opened.data).value("window", std::uint64_t{0}));
        rig.pumpFor(100);
        bringAbove(other, {app.hwnd(), editor}, [&] { rig.pumpOnce(); });
        const auto early = runWhileBlocked(rig, app, editor, slot++, raiseApp, 300);
        std::cout << describe(std::string(owned ? "con dueño" : "sin dueño") +
                                  ", bloqueo de 7 s, la app se trae al frente a los 0,3 s",
                              early)
                  << std::endl;
        bringAbove(other, {app.hwnd(), editor}, [&] { rig.pumpOnce(); });
        const auto late = runWhileBlocked(rig, app, editor, slot++, raiseApp, 5800);
        std::cout << describe(std::string(owned ? "con dueño" : "sin dueño") +
                                  ", bloqueo de 7 s, la app se trae al frente a los 5,8 s (motor ya «no responde»)",
                              late)
                  << std::endl;
        CHECK(rig.call(EditorClose{PluginId{1}}).ok);
        rig.pumpFor(100);
    }
}

TEST_CASE("ws123 risk: stopping the engine with an owned editor open", "[ws123][window][risk]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    testing::DataDirGuard dataDir;
    seedTestPluginCatalog(dataDir.path);
    const auto session = writeSession(dataDir.path, {ws056::testPluginRef()}, "ws123-stop");
    const auto layout = layoutOn(virtualDisplays()[0]);
    TestAppWindow app(appOptions(layout));
    EngineRig rig(juce, session, testPluginFormats(0), virtualDisplays);
    rig.pumpFor(200);
    requireWindowsAllowed();
    const auto opened = rig.call(openCommand(layout, app.hwnd()));
    REQUIRE(opened.ok);
    const auto editor = handleOf(json::parse(opened.data).value("window", std::uint64_t{0}));
    REQUIRE(GetWindow(editor, GW_OWNER) == app.hwnd());
    rig.pumpFor(100);

    const auto start = Clock::now();
    rig.client.close();
    rig.engine->stop();
    rig.engine.reset();
    const auto end = Clock::now();
    juce.runFor(50);
    const auto ticks = app.ticksBetween(start, end);
    CHECK(IsWindow(editor) == 0);
    CHECK(IsWindow(app.hwnd()) != 0);
    CHECK(ownedWindowsOf(app.hwnd()).empty()); // la app no queda con ventanas owned huérfanas
    CHECK(ticks.maxGapMs < 500.0);
    CHECK(GetWindow(app.hwnd(), GW_OWNER) == nullptr);
    std::cout << "[06] ws123 riesgo cierre del motor con el editor owned abierto: stop " << fixed(msBetween(start, end))
              << " ms; la app siguió repintando (" << ticks.ticks << " ticks, mayor hueco " << fixed(ticks.maxGapMs)
              << " ms); ventanas owned (de otros hilos) que le quedan a la app: "
              << describeWindows(ownedWindowsOf(app.hwnd())) << std::endl;
}
#endif
