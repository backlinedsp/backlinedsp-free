// WS-235 (seguimiento de WS-234): (1) la rama de PRODUCCIÓN de `PluginScreen::userSees()` con una ventana nativa real
// del host de pruebas, FUERA del escritorio (como los tests de editores): el Rack oculto por su padre, y la ventana
// quitada del escritorio (recreándose), no dejan pasar ninguna orden de editor; (2) la reanudación al volver el Rack
// con el motor real en proceso (plugins de prueba con editor, escáner con su trabajador FALSO): una sola orden. Antes
// de abrir cada ventana se comprueba el primer plano por pid y la inactividad (windowBlocker): si no procede, SKIP. Sin
// entrada simulada. Nombres de TEST_CASE sólo ASCII; etiqueta [ws235]. Las líneas «[08]» son mediciones de la
// evidencia.

#include "ChainTestSupport.h"
#include "Ws032bSupport.h"

#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;
using namespace chain_test;
using json = nlohmann::json;

namespace
{
using Kind = MockEngine::EditorCall::Kind;

SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    s.channels = {voz};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz")};
    s.nextId.ch = 2;
    s.nextId.pl = 3;
    return s;
}

int callsSince(const MockEngine& engine, std::size_t from, std::uint32_t plugin)
{
    int n = 0;
    for (std::size_t i = from; i < engine.editorCalls().size(); ++i)
        n += engine.editorCalls()[i].plugin == pl(plugin) ? 1 : 0;
    return n;
}

std::string visibilityOf(EditorRig& rig, PluginId id)
{
    const auto raw = rig.rawState();
    if (!raw.contains("editors") || !raw["editors"].contains(toString(id)))
        return "ausente";
    return raw["editors"][toString(id)].value("visibility", std::string("?"));
}
} // namespace

TEST_CASE("ws235 window: in a real offscreen window the hidden Rack and a window being recreated send no editor orders",
          "[ws235][window]")
{
    if (const auto blocker = windowBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
    juce::ScopedJuceInitialiser_GUI init;
    MockEngine engine(session(), EditionLimits::unlimited());
    engine.setStageGainsPublished(true);
    for (std::uint32_t n = 1; n <= 2; ++n)
    {
        engine.setHasEditor(pl(n), true);
        engine.setEditorNaturalSize(pl(n), 600, 536);
    }
    // ventana (con peer) > intermedio (lo que oculta «otra pestaña») > Rack
    juce::Component root;
    juce::Component tab;
    RackViewOptions options;
    options.animate = false;
    RackView rack(engine, options);
    rack.setPluginLibrary(&engine);
    rack.onPluginScreenCreated = [](PluginScreen& s)
    {
        s.setForegroundRequests(false);
        s.setDisplayOverride(0);
    };
    rack.floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
    rack.floatingEditors().setDisplayOverride(0);
    root.addAndMakeVisible(tab);
    tab.addAndMakeVisible(rack);
    const auto origin = EditorRig::offscreenOrigin(); // fuera del escritorio visible
    root.setBounds(origin.x, origin.y, 1366, 768);
    tab.setBounds(0, 0, 1366, 768);
    rack.setBounds(0, 0, 1366, 768);
    root.addToDesktop(juce::ComponentPeer::windowIsTemporary); // ventana real, sin activar, fuera del escritorio
    root.setVisible(true);
    REQUIRE(root.getPeer() != nullptr);
    REQUIRE(root.getPeer()->getBounds().getX() >= origin.x - 8); // nunca dentro del escritorio real

    rack.showPluginScreen(true, pl(2));
    auto* screen = rack.pluginScreen();
    REQUIRE(screen != nullptr);
    REQUIRE(screen->editorDocked());
    CHECK(screen->userSees());

    // (1) lo oculta su padre (no el propio Rack): `RackView::visibilityChanged` no se entera, sólo `userSees()`
    tab.setVisible(false);
    CHECK(rack.isVisible());
    CHECK_FALSE(screen->userSees());
    auto mark = engine.editorCalls().size();
    rack.toggleFloatingEditor(pl(1));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
    std::cout << "[08] ws235 ventana real, padre oculto: ordenes sobre el plugin 2 tras el ojo del 1 = "
              << callsSince(engine, mark, 2) << std::endl;
    CHECK(callsSince(engine, mark, 2) == 0);
    rack.floatingEditors().closeAll();
    tab.setVisible(true);
    CHECK(screen->userSees());

    // (2) la ventana se está recreando (sin peer): en producción NO vale como visible
    root.removeFromDesktop();
    CHECK(root.getPeer() == nullptr);
    CHECK_FALSE(screen->userSees());
    mark = engine.editorCalls().size();
    rack.toggleFloatingEditor(pl(1));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
    std::cout << "[08] ws235 ventana real sin peer: ordenes sobre el plugin 2 tras el ojo del 1 = "
              << callsSince(engine, mark, 2) << std::endl;
    CHECK(callsSince(engine, mark, 2) == 0);
    rack.floatingEditors().closeAll();
    rack.showPluginScreen(false);
}

TEST_CASE("ws235 real: the Rack coming back reopens the embedded editor with one order, real engine",
          "[ws235][real][window]")
{
    WS_NO_FOREGROUND_STEAL();
    EditorRig rig;
    const auto a = rig.addPlugin(kEditorPlugin, 1);
    REQUIRE(a.value != 0);
    const auto virtualDisplay = makeVirtualDisplays()[0];
    RackViewOptions options;
    options.animate = false;
    RackView rack(rig.source, options);
    rack.setSize(1280, 800);
    rack.setVisible(true);
    rack.floatingEditors().setAreasOverride(
        {{virtualDisplay.userX, virtualDisplay.userY, virtualDisplay.userWidth, virtualDisplay.userHeight}});
    rack.floatingEditors().setDisplayOverride(0);
    rack.floatingEditors().setForegroundRequests(false);
    rack.onPluginScreenCreated = [](PluginScreen& s)
    {
        s.setForegroundRequests(false);
        s.setDisplayOverride(0);
    };
    rack.showMode(Mode::Rack);
    rig.settle(300);
    const auto orders = [&](std::size_t from)
    {
        std::string text;
        int editorOrders = 0;
        for (std::size_t i = from; i < rig.outcomes.size(); ++i)
            if (rig.outcomes[i].type.rfind("editor.", 0) == 0)
            {
                text += " " + rig.outcomes[i].type + "(pl" + std::to_string(rig.outcomes[i].plugin.value) + ")";
                ++editorOrders;
            }
        return std::make_pair(editorOrders, text);
    };

    const auto guardBefore = [&]
    {
        if (const auto blocker = windowBlocker(); !blocker.empty())
            SKIP("ventana de prueba no abierta: " << blocker);
    };
    guardBefore();
    rack.showPluginScreen(true, a);
    REQUIRE(rack.pluginScreenVisible());
    rack.pluginScreen()->setAutoOpenAllowed(true);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "visible"; }, std::chrono::seconds(30)));

    // (a) se oculta el Rack, el motor contesta, vuelve
    const auto countType = [&](const char* type)
    { return std::count_if(rig.outcomes.begin(), rig.outcomes.end(), [&](const auto& o) { return o.type == type; }); };
    const auto hidesBefore = countType("editor.hide");
    rack.setVisible(false);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "hidden"; }, std::chrono::seconds(30)));
    // WS-270 r2: «el motor contesta» de verdad: el estado llega antes que la respuesta de `editor.hide`.
    REQUIRE(rig.waitFor([&] { return countType("editor.hide") == hidesBefore + 1; }));
    rig.settle(300);
    guardBefore();
    auto mark = rig.outcomes.size();
    rack.setVisible(true);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "visible"; }, std::chrono::seconds(30)));
    rig.settle(800);
    auto [n1, text1] = orders(mark);
    std::cout << "[08] ws235 real reanudar (hide contestado):" << text1 << " (" << n1 << " ordenes)" << std::endl;
    CHECK(n1 == 1);

    // (b) se oculta y vuelve sin esperar la respuesta del motor al hide (estado viejo)
    mark = rig.outcomes.size();
    rack.setVisible(false);
    guardBefore();
    rack.setVisible(true);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "visible"; }, std::chrono::seconds(30)));
    rig.settle(1200);
    auto [n2, text2] = orders(mark);
    std::cout << "[08] ws235 real reanudar (sin esperar al hide):" << text2 << " (" << n2 << " ordenes)" << std::endl;
    CHECK(n2 <= 2); // el hide de soltar y UNA orden de apertura

    rack.pluginScreen()->close();
    (void)rig.source.closeEditor(a);
    (void)rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(20));
}
