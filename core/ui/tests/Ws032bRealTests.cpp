// WS-032 (b): la pantalla del plugin contra el motor real en proceso (audio simulado, plugins de prueba con y sin
// editor). Los casos [window] hacen que el motor cree una ventana de editor de verdad: se abren FUERA de la zona
// visible del escritorio, sin pedir el primer plano (PluginScreen::setForegroundRequests(false)) y sólo tras comprobar
// el primer plano y la inactividad del usuario antes de cada apertura (WindowTestGate.h); si no se puede, SKIP con el
// motivo. El motor de prueba tiene pantallas virtuales (WS-068): fullscreen=true ocupa una de ellas, nunca una real.
// Sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "OutcomeSupport.h"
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
std::string keyOf(PluginId id)
{
    return toString(id);
}

/// El nodo `editors[plId]` del documento crudo del motor, o null si no existe.
json editorNode(EditorRig& rig, PluginId id)
{
    const auto raw = rig.rawState();
    if (!raw.contains("editors") || !raw["editors"].contains(keyOf(id)))
        return nullptr;
    return raw["editors"][keyOf(id)];
}

/// WS-063: un editor de tamano fijo no se estira a los `bounds` pedidos: la ventana toma su tamano y se centra en ellos
/// (tolerancia de 16 px por el marco). Comprueba lo publicado contra lo pedido.
void checkCenteredIn(const json& node, const EditorPlacement& sent)
{
    constexpr int tolerance = 16;
    const int x = node["bounds"]["x"].get<int>();
    const int y = node["bounds"]["y"].get<int>();
    const int w = node["bounds"]["width"].get<int>();
    const int h = node["bounds"]["height"].get<int>();
    CHECK(w > 0);
    CHECK(h > 0);
    CHECK(w <= sent.width + tolerance);
    CHECK(h <= sent.height + tolerance);
    CHECK(std::abs((x + w / 2) - (sent.x + sent.width / 2)) <= tolerance);
    CHECK(std::abs((y + h / 2) - (sent.y + sent.height / 2)) <= tolerance);
}

bool editorsEmpty(EditorRig& rig)
{
    return rig.rawState()["editors"].empty();
}
} // namespace

TEST_CASE("ws032b real: un plugin con editor publica hasEditor y empieza con el editor cerrado", "[ws032b][real]")
{
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    const auto detail = rig.source.pluginDetail(id);
    CHECK(detail.known);
    CHECK(detail.hasEditor);
    CHECK(detail.editor == EditorStatus::Closed);
    CHECK(detail.editorError.empty());
    CHECK(editorsEmpty(rig));

    auto& screen = rig.makeScreen(id);
    CHECK(screen.state().hasEditor);
    CHECK(screen.paramsButton().isVisible()); // WS-113: «Parametros» y «Flotante» en la barra
    CHECK(screen.floatButton().isVisible());
    CHECK_FALSE(screen.showsEditorMarker()); // la apertura automatica de la prueba esta desactivada
    CHECK(screen.bannerText().isEmpty());
    CHECK(screen.paramList().controlCount() >= 1); // la UI generica funciona con los parametros reales
}

TEST_CASE("ws032b real: un plugin sin editor no ofrece el boton y explica por que", "[ws032b][real]")
{
    EditorRig rig;
    const auto id = rig.addPlugin(kNoGuiPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id);
    CHECK_FALSE(screen.state().hasEditor);
    CHECK_FALSE(screen.editorButton().isVisible());
    CHECK_FALSE(screen.floatButton().isVisible());
    CHECK_FALSE(screen.paramsButton().isVisible());

    const auto before = rig.outcomes.size();
    screen.openEditor(false); // no se envia nada: el catalogo ya dice que no hay editor
    rig.settle(100);
    backlinedsp::testing::expectResponseCount(rig, before, 0);
    CHECK(screen.statusText() == juce::String::fromUTF8(editorUnavailableText(false, {}).c_str()));
    CHECK(screen.statusText().containsIgnoreCase("no tiene editor propio"));
    CHECK(editorsEmpty(rig));
}

TEST_CASE("ws032b real: el rechazo plugin.noEditor del motor llega al detalle y no abre ventana", "[ws032b][real]")
{
    EditorRig rig;
    const auto id = rig.addPlugin(kNoGuiPlugin);
    REQUIRE(id.value != 0);
    // Se fuerza la orden por la fuente (la pantalla no la enviaria): el motor contesta con su codigo estable.
    EditorPlacement placement;
    placement.x = EditorRig::offscreenOrigin().x; // por si acaso el motor creara algo, fuera del escritorio
    placement.y = EditorRig::offscreenOrigin().y;
    placement.fullscreen = false;
    REQUIRE(placementHazard(placement).empty()); // el rechazo no abre ventana, pero la aserción vale igual
    REQUIRE(rig.source.openEditor(id, placement, EditorFocus{}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("editor.open") != nullptr; }));
    const auto* outcome = rig.outcomeOf("editor.open");
    CHECK(outcome->result == CommandResult::Invalid);
    CHECK(outcome->errorCode == "plugin.noEditor");
    CHECK(outcome->plugin == id);
    REQUIRE(rig.waitFor([&] { return !rig.source.pluginDetail(id).editorError.empty(); }));
    CHECK(rig.source.pluginDetail(id).editorError == outcome->message);
    CHECK(rig.source.pluginDetail(id).editor == EditorStatus::Closed);
    CHECK(editorsEmpty(rig));
}

TEST_CASE("ws032b real: una orden de editor que sale bien borra el rechazo anterior", "[ws032b][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    // editor.show sobre un editor que no esta abierto: el motor lo rechaza (plugin.noEditor: usa editor.open).
    REQUIRE(rig.source.showEditor(id, EditorFocus{}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.pluginDetail(id).editorError.empty(); }));
    CHECK(rig.outcomeOf("editor.show")->errorCode == "plugin.noEditor");

    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    CHECK(screen.bannerText().isNotEmpty()); // el motor dijo que no y la UI generica lo cuenta
    CHECK(screen.bannerBounds().getHeight() > 0);
    CHECK(screen.paramList().controlCount() >= 1);

    WS032B_BEFORE_OPEN(screen);
    const auto placement = screen.editorPlacement();
    REQUIRE(placement.x > juce::Desktop::getInstance().getDisplays().getTotalBounds(false).getRight());
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    // WS-266: el motor publica el delta (editor Visible) ANTES de contestar la orden (EngineImpl.cpp, publishChanges y
    // luego reply) y la fuente guarda cuadro y respuesta en buzones distintos: un update() puede ver el editor visible
    // con el rechazo anterior aún en el aviso. Se espera a que llegue la respuesta que lo borra.
    REQUIRE(
        rig.waitFor([&] { return rig.source.pluginDetail(id).editorError.empty() && screen.bannerText().isEmpty(); }));
    CHECK(rig.source.pluginDetail(id).editor == EditorStatus::Visible);
    CHECK(rig.source.pluginDetail(id).editorError.empty());
    CHECK(screen.bannerText().isEmpty());
    CHECK(screen.showsEditorMarker());
}

TEST_CASE("ws032b real: editor.open abre la ventana del motor y la pantalla sigue su estado", "[ws032b][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    const auto placement = screen.editorPlacement();
    REQUIRE(placement.x > juce::Desktop::getInstance().getDisplays().getTotalBounds(false).getRight());

    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    CHECK(screen.showsEditorMarker());
    CHECK(screen.paramsButton().isVisible());
    const auto node = editorNode(rig, id);
    REQUIRE(node.is_object());
    CHECK(node["visibility"] == "visible");
    // La proyeccion coincide con lo que publica el motor.
    const auto window = screen.state().editorWindow;
    CHECK(window.x == node["bounds"]["x"].get<int>());
    CHECK(window.y == node["bounds"]["y"].get<int>());
    CHECK(window.width == node["bounds"]["width"].get<int>());
    CHECK(window.height == node["bounds"]["height"].get<int>());
    CHECK(window.display == node["display"].get<int>());
    CHECK(window.fullscreen == node["fullscreen"].get<bool>());
    CHECK(window.width > 0);
    CHECK(window.height > 0);

    // «Parametros» oculta la ventana (editor.hide) y abre la hoja con la lista; el editor sigue existiendo (oculto).
    screen.paramsButton().onClick();
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Hidden; }));
    CHECK_FALSE(screen.showsEditorMarker());
    CHECK(editorNode(rig, id)["visibility"] == "hidden");

    // Cerrarlo del todo lo quita de `editors`.
    REQUIRE(rig.source.closeEditor(id) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Closed; }));
    CHECK(editorsEmpty(rig));
    CHECK_FALSE(screen.showsEditorMarker());
    CHECK(screen.state().valid);
}

TEST_CASE("ws032b real: lo que manda la UI como bounds y display es lo que el motor publica", "[ws032b][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    const auto sent = screen.editorPlacement();
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    REQUIRE(sent.x > displays.getTotalBounds(false).getRight()); // nunca sobre el escritorio visible

    // Esquina y tamaño del hueco bajo la barra, en pixeles logicos de JUCE (no fisicos).
    const auto body = screen.bodyBounds();
    const auto origin = screen.localPointToGlobal(body.getPosition());
    CHECK(sent.x == origin.x);
    CHECK(sent.y == origin.y);
    CHECK(sent.width == body.getWidth());
    CHECK(sent.height == body.getHeight());
    CHECK(sent.y > EditorRig::offscreenOrigin().y); // bajo la barra
    // `display` es un indice de Desktop::getDisplays() valido.
    CHECK(sent.display >= 0);
    CHECK(sent.display < std::max(1, displays.displays.size()));

    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    const auto node = editorNode(rig, id);
    REQUIRE(node.is_object());
    // El motor centra la ventana (de tamano fijo) en los bounds pedidos y publica lo aplicado (WS-063).
    checkCenteredIn(node, sent);
    CHECK(node["display"].get<int>() == sent.display);
    CHECK(sent.display == 0); // la pantalla virtual 0 del motor
    CHECK(node["fullscreen"].get<bool>() == sent.fullscreen);
    CHECK_FALSE(node["fullscreen"].get<bool>());
    // Lo publicado no toca el escritorio real.
    CHECK(juce::Rectangle<int>(node["bounds"]["x"].get<int>(), node["bounds"]["y"].get<int>(),
                               node["bounds"]["width"].get<int>(), node["bounds"]["height"].get<int>())
              .getIntersection(displays.getTotalBounds(false))
              .isEmpty());
    std::cout << "[03] ws032b bounds: pedido (" << sent.x << "," << sent.y << " " << sent.width << "x" << sent.height
              << " display " << sent.display << " fullscreen " << sent.fullscreen << "); publicado ("
              << node["bounds"]["x"].get<int>() << "," << node["bounds"]["y"].get<int>() << " "
              << node["bounds"]["width"].get<int>() << "x" << node["bounds"]["height"].get<int>() << " display "
              << node["display"].get<int>() << " fullscreen " << node["fullscreen"].get<bool>() << "); pantallas "
              << displays.displays.size() << std::endl;
}

TEST_CASE("ws032b real: la asercion previa rechaza colocaciones que tocarian el escritorio", "[ws032b][real]")
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    EditorPlacement safe;
    safe.x = total.getRight() + 400;
    safe.y = total.getY() + 100;
    safe.width = 480;
    safe.height = 320;
    safe.fullscreen = false;
    CHECK(placementHazard(safe).empty());

    auto full = safe; // pantalla completa en una pantalla virtual: segura
    full.fullscreen = true;
    full.display = 0;
    CHECK(placementHazard(full).empty());
    full.display = kVirtualDisplayCount - 1;
    CHECK(placementHazard(full).empty());

    auto fullReal = full; // pantalla completa en un display que no es virtual (uno real): rechazada
    fullReal.display = kVirtualDisplayCount;
    CHECK_FALSE(placementHazard(fullReal).empty());
    fullReal.display = -1;
    CHECK_FALSE(placementHazard(fullReal).empty());

    auto inside = safe; // bounds sobre el escritorio real
    inside.x = total.getX() + 10;
    inside.y = total.getY() + 10;
    CHECK_FALSE(placementHazard(inside).empty());

    auto straddling = safe; // una esquina dentro basta
    straddling.x = total.getRight() - 5;
    CHECK_FALSE(placementHazard(straddling).empty());

    // Caso negativo extremo a extremo: una pantalla cuyo hueco cae sobre el escritorio real no pasa la aserción, y no
    // se abre nada. Fuera del escritorio (la raíz de las pruebas) sí pasa. WS-113: la UI nunca pide pantalla completa.
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    CHECK_FALSE(screen.editorPlacement().fullscreen);
    CHECK(placementHazard(screen.editorPlacement()).empty());
    rig.root->setTopLeftPosition(total.getX() + 10, total.getY() + 10); // la raíz sobre el escritorio real
    CHECK_FALSE(placementHazard(screen.editorPlacement()).empty());
    rig.settle(50);
    CHECK(editorsEmpty(rig));
}

TEST_CASE("ws032b real: saltar al siguiente slot con el editor abierto oculta el anterior y abre el siguiente",
          "[ws032b][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto first = rig.addPlugin(kEditorPlugin);
    const auto second = rig.addPlugin(kSecondEditorPlugin);
    const auto plain = rig.addPlugin(kNoGuiPlugin);
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    REQUIRE(plain.value != 0);
    auto& screen = rig.makeScreen(first, EditorRig::offscreenOrigin());
    REQUIRE(screen.editorPlacement().x > juce::Desktop::getInstance().getDisplays().getTotalBounds(false).getRight());

    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; }));

    WS032B_BEFORE_OPEN(screen); // antes de cada apertura, tambien en la navegacion
    REQUIRE(screen.goNext());
    REQUIRE(rig.waitFor(
        [&]
        {
            return rig.source.pluginDetail(first).editor == EditorStatus::Hidden &&
                   rig.source.pluginDetail(second).editor == EditorStatus::Visible;
        }));
    CHECK(screen.plugin() == second);
    CHECK(screen.showsEditorMarker());
    CHECK(editorNode(rig, first)["visibility"] == "hidden");
    CHECK(editorNode(rig, second)["visibility"] == "visible");

    // Hacia un plugin sin editor: se oculta el anterior y la pantalla se queda en la UI generica.
    REQUIRE(screen.goNext());
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(second).editor == EditorStatus::Hidden; }));
    CHECK(screen.plugin() == plain);
    CHECK_FALSE(screen.showsEditorMarker());
    CHECK(screen.paramList().controlCount() >= 1);
    CHECK(rig.outcomeOf("editor.open")->errorCode.empty()); // la ultima orden de editor salio bien
}

TEST_CASE("ws032b real: volver o cambiar de pantalla oculta la ventana del motor", "[ws032b][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    REQUIRE(screen.editorPlacement().x > juce::Desktop::getInstance().getDisplays().getTotalBounds(false).getRight());

    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    screen.backButton().onClick(); // Volver
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Hidden; }));
    CHECK(rig.closed == 1);

    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    screen.releaseEditor(); // lo que hace RackView al cambiar de pantalla
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Hidden; }));
    CHECK(rig.closed == 1); // releaseEditor no avisa a onClose
}

TEST_CASE("ws032b real: quitar el plugin con el editor abierto cierra la ventana y devuelve el Rack",
          "[ws032b][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    REQUIRE(screen.editorPlacement().x > juce::Desktop::getInstance().getDisplays().getTotalBounds(false).getRight());

    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));

    REQUIRE(rig.source.removePlugin(id) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.closed >= 1; }));
    CHECK_FALSE(screen.state().valid);
    CHECK(editorsEmpty(rig)); // el motor cierra el editor antes de retirar el plugin
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("plugin.remove") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    CHECK(rig.outcomeOf("plugin.remove")->errorCode.empty());
}

TEST_CASE("ws032b real: reemplazar el plugin con el editor abierto lo cierra y la pantalla no muestra error",
          "[ws032b][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    if (rig.source.catalog().empty())
        REQUIRE(rig.scan());
    const auto other = std::find_if(rig.source.catalog().begin(), rig.source.catalog().end(),
                                    [](const PluginDescription& d) { return d.ref.name == kNoGuiPlugin; });
    REQUIRE(other != rig.source.catalog().end());
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    REQUIRE(screen.editorPlacement().x > juce::Desktop::getInstance().getDisplays().getTotalBounds(false).getRight());

    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));

    REQUIRE(rig.source.replacePlugin(id, other->ref) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("plugin.replace") != nullptr; }));
    CHECK(rig.outcomeOf("plugin.replace")->errorCode.empty());
    REQUIRE(rig.waitFor([&] { return editorsEmpty(rig); }));
    // Si el plugin conserva el id, la pantalla vuelve a la UI generica; si no, vuelve al Rack. Sin error en ningun
    // caso.
    CHECK_FALSE(screen.showsEditorMarker());
    CHECK(screen.statusText().isEmpty());
    CHECK(screen.bannerText().isEmpty());
}
