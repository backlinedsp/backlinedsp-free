// WS-092: editor nativo por defecto contra el motor real en proceso (audio simulado, plugin de prueba con editor).
// El motor crea de verdad una ventana de editor SIN marco: se abre FUERA de la zona visible del escritorio (pantalla
// virtual de WS-068, bounds lejos de las pantallas reales), sin pedir el primer plano y sólo tras comprobar el primer
// plano y la inactividad del usuario antes de cada apertura (WindowTestGate.h); si no se puede, SKIP con el motivo.
// Sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws032bSupport.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;
using json = nlohmann::json;

namespace
{
struct SyncSpy final : EditorWindowSync
{
    bool placeBelow(std::int64_t editorWindow, void*) override
    {
        calls.push_back(editorWindow);
        return true;
    }
    std::vector<std::int64_t> calls;
};

json editorNode(EditorRig& rig, PluginId id)
{
    const auto raw = rig.rawState();
    if (!raw.contains("editors") || !raw["editors"].contains(toString(id)))
        return nullptr;
    return raw["editors"][toString(id)];
}

int boundsOf(const json& node, const char* key)
{
    return node["bounds"][key].get<int>();
}
} // namespace

TEST_CASE("ws092 real: al entrar se abre sin marco sobre el hueco y lo publicado es lo pedido", "[ws092][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin()); // sin apertura automática todavía
    auto spy = std::make_shared<SyncSpy>();
    screen.setWindowSync(spy);
    const auto sent = screen.editorPlacement();
    REQUIRE(sent.frame == EditorFrame::None);
    REQUIRE_FALSE(sent.fullscreen);
    REQUIRE(sent.x > juce::Desktop::getInstance().getDisplays().getTotalBounds(false).getRight());

    WS032B_BEFORE_OPEN(screen);
    screen.showPlugin(id, false);    // la entrada no es un gesto: el motor nunca recibe bringToFront
    screen.setAutoOpenAllowed(true); // WS-113: tras la guarda; abre el editor solo
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    REQUIRE(screen.showsEditorMarker());
    CHECK(screen.editorBodyActive());
    CHECK(screen.editorDocked());

    const auto node = editorNode(rig, id);
    REQUIRE(node.is_object());
    CHECK(node["visibility"] == "visible");
    CHECK(node["frame"] == "none"); // WS-086 (b): el marco real de la ventana
    CHECK_FALSE(node["fullscreen"].get<bool>());
    CHECK(node["display"].get<int>() == 0); // la pantalla virtual 0
    CHECK(screen.state().editorWindow.frame == "none");
    // Los bounds publicados son los pedidos (el editor de prueba es redimensionable: se adapta al hueco)
    constexpr int tolerance = 2;
    CHECK(std::abs(boundsOf(node, "x") - sent.x) <= tolerance);
    CHECK(std::abs(boundsOf(node, "y") - sent.y) <= tolerance);
    CHECK(std::abs(boundsOf(node, "width") - sent.width) <= tolerance);
    CHECK(std::abs(boundsOf(node, "height") - sent.height) <= tolerance);
    std::cout << "[03] ws092 hueco: pedido (" << sent.x << "," << sent.y << " " << sent.width << "x" << sent.height
              << " frame none); publicado (" << boundsOf(node, "x") << "," << boundsOf(node, "y") << " "
              << boundsOf(node, "width") << "x" << boundsOf(node, "height") << " frame " << node["frame"] << ")\n";
    // La orden salió sin primer plano
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("editor.open") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const auto* outcome = rig.outcomeOf("editor.open");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
    CHECK(outcome->data.find("\"foreground\":false") != std::string::npos);

#if defined(_WIN32)
    // `result.window` llega a la UI y se usa para el orden Z
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editorWindow != 0; }));
    const auto handle = rig.source.pluginDetail(id).editorWindow;
    CHECK(screen.state().editorHandle == handle);
    REQUIRE(rig.waitFor([&] { return !spy->calls.empty(); }));
    CHECK(spy->calls.front() == handle);
#endif
}

TEST_CASE("ws092 real: la ventana del editor sigue a la de la app, se oculta al minimizar y al salir",
          "[ws092][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    const auto origin = EditorRig::offscreenOrigin();
    auto& screen = rig.makeScreen(id, origin);
    auto spy = std::make_shared<SyncSpy>();
    screen.setWindowSync(spy);
    WS032B_BEFORE_OPEN(screen);
    screen.showPlugin(id, false);
    screen.setAutoOpenAllowed(true);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    const auto first = editorNode(rig, id);
    REQUIRE(first.is_object());

    // Mover la ventana de la app 60 px a la derecha y 30 abajo: el editor la sigue (un único editor.show)
    const auto shows = [&] { return rig.outcomeOf("editor.show") != nullptr; };
    CHECK_FALSE(shows());
    const auto before = screen.editorPlacement();
    rig.root->setTopLeftPosition(origin.x + 60, origin.y + 30);
    INFO("antes x=" << before.x << " despues x=" << screen.editorPlacement().x << " docked=" << screen.editorDocked());
    CHECK(screen.followPending());
    const auto sent = screen.editorPlacement();
    REQUIRE(placementHazard(sent).empty());
    screen.flushFollow();
    REQUIRE(rig.waitFor(
        [&]
        {
            const auto node = editorNode(rig, id);
            return node.is_object() && std::abs(boundsOf(node, "x") - sent.x) <= 2;
        }));
    const auto moved = editorNode(rig, id);
    CHECK(std::abs(boundsOf(moved, "x") - (boundsOf(first, "x") + 60)) <= 2);
    CHECK(std::abs(boundsOf(moved, "y") - (boundsOf(first, "y") + 30)) <= 2);
    CHECK(moved["frame"] == "none");
    CHECK(moved["visibility"] == "visible");
    REQUIRE(rig.waitFor(shows)); // WS-270 r2: la respuesta, no sólo el estado
    CHECK(rig.outcomeOf("editor.show") != nullptr);
    CHECK(rig.outcomeOf("editor.show")->result == CommandResult::Ok);
    CHECK(spy->calls.size() >= 1);

    // Minimizar: se oculta; restaurar: vuelve en su sitio
    screen.windowMinimised(true);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Hidden; }));
    CHECK(editorNode(rig, id)["visibility"] == "hidden");
    WS032B_BEFORE_OPEN(screen);
    screen.windowMinimised(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    CHECK(std::abs(boundsOf(editorNode(rig, id), "x") - sent.x) <= 2);

    // Salir de la pantalla: se oculta (sin cerrar la ventana)
    screen.releaseEditor();
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Hidden; }));
    CHECK_FALSE(screen.editorWanted());

    // Limpieza: nada de ventanas vivas al terminar
    REQUIRE(rig.source.closeEditor(id) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Closed; }));
}

TEST_CASE("ws092 real: un plugin sin editor no abre ventana ni muestra aviso con la preferencia activa",
          "[ws092][real]")
{
    EditorRig rig;
    const auto id = rig.addPlugin(kNoGuiPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin(), true); // apertura automática activa
    CHECK_FALSE(screen.state().hasEditor);
    CHECK_FALSE(screen.editorBodyActive());
    CHECK(screen.bannerText().isEmpty());
    rig.settle(100);
    CHECK(rig.outcomeOf("editor.open") == nullptr); // no se envió nada
    CHECK(rig.rawState()["editors"].empty());
    CHECK(screen.paramList().controlCount() >= 1);
}
