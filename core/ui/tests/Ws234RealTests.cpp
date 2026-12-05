// WS-234: el ojo del Rack con DOS plugins con editor en un canal, contra el motor REAL en proceso (audio simulado) y
// los plugins de prueba con editor nativo (ProbeEditor / ProbeEditorTwo; escáner con su trabajador FALSO, nunca
// carpetas ni plugins del sistema). Las ventanas de editor caen en las pantallas virtuales del host de editores (fuera
// del escritorio), sin pedir el primer plano, y sólo tras comprobar el primer plano por pid y la inactividad del
// usuario ANTES DE CADA APERTURA (windowBlocker): si no se puede, SKIP con el motivo. Sin entrada simulada. Nombres de
// TEST_CASE sólo ASCII; etiqueta [ws234]. Las líneas «[08]» son las mediciones de la evidencia.

#include "Ws032bSupport.h"

#include "backlinedsp/ui/FloatingEditors.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;
using json = nlohmann::json;

namespace
{
json editorNode(EditorRig& rig, PluginId id)
{
    const auto raw = rig.rawState();
    if (!raw.contains("editors") || !raw["editors"].contains(toString(id)))
        return nullptr;
    return raw["editors"][toString(id)];
}

std::string visibilityOf(EditorRig& rig, PluginId id)
{
    const auto n = editorNode(rig, id);
    return n.is_object() ? n.value("visibility", std::string("?")) : std::string("ausente");
}

std::string frameOf(EditorRig& rig, PluginId id)
{
    const auto n = editorNode(rig, id);
    return n.is_object() ? n.value("frame", std::string("?")) : std::string("-");
}

PluginCardView* cardOf(RackView& rack, PluginId id)
{
    for (int i = 0; i < rack.columnCount(); ++i)
        if (auto* c = rack.column(i)->cards().cardFor(id))
            return c;
    return nullptr;
}

/// Antes de cada apertura: colocación segura y primer plano / inactividad.
#define WS234_BEFORE_OPEN(rack_, id_)                                                                                  \
    do                                                                                                                 \
    {                                                                                                                  \
        const auto hazard_ = ::backlinedsp::ws032b::placementHazard((rack_).floatingEditors().placementFor(id_));      \
        INFO("colocacion insegura, no se abre: " << hazard_);                                                          \
        REQUIRE(hazard_.empty());                                                                                      \
        if (const auto blocker_ = ::backlinedsp::ws032b::windowBlocker(); !blocker_.empty())                           \
            SKIP("ventana de prueba no abierta: " << blocker_);                                                        \
    } while (false)

struct Scene
{
    Scene()
    {
        first = rig.addPlugin(kEditorPlugin);
        second = rig.addPlugin(kSecondEditorPlugin);
        REQUIRE(first.value != 0);
        REQUIRE(second.value != 0);
        const auto virtualDisplay = makeVirtualDisplays()[0];
        RackViewOptions options;
        options.animate = false;
        rack = std::make_unique<RackView>(rig.source, options);
        rack->setSize(1280, 800);
        rack->setVisible(true); // sin ventana: el Rack "se ve" (userSees)
        rack->floatingEditors().setAreasOverride(
            {{virtualDisplay.userX, virtualDisplay.userY, virtualDisplay.userWidth, virtualDisplay.userHeight}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->floatingEditors().setForegroundRequests(false);
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
        };
        rack->showMode(Mode::Rack);
        rig.settle(300);
    }
    ~Scene()
    {
        rack->floatingEditors().closeAll();
        (void)rig.source.closeEditor(first);
        (void)rig.source.closeEditor(second);
        (void)rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(20));
        rack.reset();
    }
    void eye(PluginId id)
    {
        auto* card = cardOf(*rack, id);
        REQUIRE(card != nullptr);
        REQUIRE(card->eyeButton().isVisible());
        card->eyeButton().onClick();
    }
    /// Las órdenes `editor.*` que el motor contestó desde la marca (tipo, plugin, resultado): quién mandó qué.
    void orders(std::size_t from, const char* when)
    {
        std::cout << "[08] ws234 real ordenes " << when << ":";
        for (std::size_t i = from; i < rig.outcomes.size(); ++i)
            if (rig.outcomes[i].type.rfind("editor.", 0) == 0)
                std::cout << " " << rig.outcomes[i].type << "(pl" << rig.outcomes[i].plugin.value << ")";
        std::cout << std::endl;
    }
    void report(const char* when)
    {
        std::cout << "[08] ws234 real " << when << ": A " << visibilityOf(rig, first) << "/" << frameOf(rig, first)
                  << ", B " << visibilityOf(rig, second) << "/" << frameOf(rig, second) << std::endl;
    }
    EditorRig rig;
    PluginId first, second;
    std::unique_ptr<RackView> rack;
};
} // namespace

TEST_CASE("ws234 real: the eye of A opens only A, then B, with real editor windows", "[ws234][real][window]")
{
    WS_NO_FOREGROUND_STEAL();
    Scene s;
    WS234_BEFORE_OPEN(*s.rack, s.first);
    s.eye(s.first);
    REQUIRE(s.rig.waitFor([&] { return visibilityOf(s.rig, s.first) == "visible"; }, std::chrono::seconds(30)));
    s.rig.settle(1200);
    s.report("ojo de A");
    CHECK(frameOf(s.rig, s.first) == "native");
    CHECK(visibilityOf(s.rig, s.second) == "ausente"); // el otro NO se abre, ni incrustado ni de ningun modo
    CHECK(s.rack->floatingEditors().contains(s.first));
    CHECK_FALSE(s.rack->floatingEditors().contains(s.second));

    WS234_BEFORE_OPEN(*s.rack, s.second);
    s.eye(s.second);
    REQUIRE(s.rig.waitFor([&] { return visibilityOf(s.rig, s.second) == "visible"; }, std::chrono::seconds(30)));
    s.rig.settle(800);
    s.report("ojo de B");
    CHECK(frameOf(s.rig, s.first) == "native");
    CHECK(frameOf(s.rig, s.second) == "native");
    CHECK(visibilityOf(s.rig, s.first) == "visible");
}

TEST_CASE("ws234 real: the eye of B alone, and after a visit to the plugin screen", "[ws234][real][window]")
{
    WS_NO_FOREGROUND_STEAL();
    Scene s;
    // visita previa: la pantalla de plugin de B abre su editor incrustado y se cierra con Atrás
    WS234_BEFORE_OPEN(*s.rack, s.second);
    s.rack->showPluginScreen(true, s.second);
    REQUIRE(s.rack->pluginScreenVisible());
    if (auto* screen = s.rack->pluginScreen())
    {
        screen->setAutoOpenAllowed(true); // tras la guarda
    }
    REQUIRE(s.rig.waitFor([&] { return visibilityOf(s.rig, s.second) == "visible"; }, std::chrono::seconds(30)));
    s.report("pantalla de B abierta");
    CHECK(frameOf(s.rig, s.second) == "none");
    s.rack->pluginScreen()->close();
    REQUIRE(s.rig.waitFor([&] { return visibilityOf(s.rig, s.second) == "hidden"; }, std::chrono::seconds(30)));
    s.rig.settle(500);
    s.report("tras Atras");

    WS234_BEFORE_OPEN(*s.rack, s.first);
    const auto mark = s.rig.outcomes.size();
    s.eye(s.first);
    REQUIRE(s.rig.waitFor([&] { return visibilityOf(s.rig, s.first) == "visible"; }, std::chrono::seconds(30)));
    s.rig.settle(1200);
    s.orders(mark, "del ojo de A tras visitar B");
    s.report("ojo de A tras visitar B");
    CHECK(frameOf(s.rig, s.first) == "native");
    CHECK(visibilityOf(s.rig, s.second) != "visible"); // B sigue oculto: nada incrustado sobre la vista
    CHECK_FALSE(s.rack->pluginScreenVisible());

    WS234_BEFORE_OPEN(*s.rack, s.second);
    s.eye(s.second);
    REQUIRE(s.rig.waitFor(
        [&] { return visibilityOf(s.rig, s.second) == "visible" && frameOf(s.rig, s.second) == "native"; },
        std::chrono::seconds(30)));
    s.rig.settle(800);
    s.report("ojo de B tras visitar B");
    CHECK(frameOf(s.rig, s.first) == "native");
    CHECK(visibilityOf(s.rig, s.first) == "visible");
}

// La secuencia del informe con el motor real: pantalla de plugin del canal 1, Atrás, ojo de un plugin del canal 2. El
// editor del canal 1 (oculto) no reaparece incrustado sobre el Rack.
TEST_CASE("ws234 real: edit in channel 1, back, eye in channel 2 leaves the hidden editor hidden",
          "[ws234][real][window]")
{
    WS_NO_FOREGROUND_STEAL();
    EditorRig rig;
    const auto a = rig.addPlugin(kEditorPlugin, 1);
    const auto b = rig.addPlugin(kSecondEditorPlugin, 2);
    REQUIRE(a.value != 0);
    REQUIRE(b.value != 0);
    const auto virtualDisplay = makeVirtualDisplays()[0];
    RackViewOptions options;
    options.animate = false;
    RackView rack(rig.source, options);
    rack.setSize(1280, 800);
    rack.setVisible(true); // sin ventana: el Rack "se ve" (userSees)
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
    WS234_BEFORE_OPEN(rack, a);
    rack.showPluginScreen(true, a);
    REQUIRE(rack.pluginScreenVisible());
    rack.pluginScreen()->setAutoOpenAllowed(true);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "visible"; }, std::chrono::seconds(30)));
    rack.pluginScreen()->close();
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "hidden"; }, std::chrono::seconds(30)));
    rig.settle(500);
    WS234_BEFORE_OPEN(rack, b);
    const auto mark = rig.outcomes.size();
    auto* card = cardOf(rack, b);
    REQUIRE(card != nullptr);
    card->eyeButton().onClick();
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, b) == "visible"; }, std::chrono::seconds(30)));
    rig.settle(1200);
    std::cout << "[08] ws234 real canal2: ordenes";
    for (std::size_t i = mark; i < rig.outcomes.size(); ++i)
        if (rig.outcomes[i].type.rfind("editor.", 0) == 0)
            std::cout << " " << rig.outcomes[i].type << "(pl" << rig.outcomes[i].plugin.value << ")";
    std::cout << "; A " << visibilityOf(rig, a) << "/" << frameOf(rig, a) << ", B " << visibilityOf(rig, b) << "/"
              << frameOf(rig, b) << std::endl;
    CHECK(visibilityOf(rig, a) == "hidden");
    CHECK(frameOf(rig, b) == "native");
    CHECK_FALSE(rack.pluginScreenVisible());
    rack.floatingEditors().closeAll();
    (void)rig.source.closeEditor(a);
    (void)rig.source.closeEditor(b);
    (void)rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(20));
}

// WS-234 (ronda de QA), motor real: (1) el Rack se oculta con la pantalla de plugin a medio uso (otra pestaña de la
// app): el editor incrustado se suelta, nada lo recoloca y al volver se reabre; (2) defensa en producción: el motor
// publica el editor incrustado como visible con la pantalla oculta y la pantalla lo vuelve a ocultar.
TEST_CASE("ws234 real: hiding the Rack releases the embedded editor and the guard hides a rogue one",
          "[ws234][real][window]")
{
    WS_NO_FOREGROUND_STEAL();
    EditorRig rig;
    const auto a = rig.addPlugin(kEditorPlugin, 1);
    const auto b = rig.addPlugin(kSecondEditorPlugin, 2);
    REQUIRE(a.value != 0);
    REQUIRE(b.value != 0);
    const auto virtualDisplay = makeVirtualDisplays()[0];
    RackViewOptions options;
    options.animate = false;
    RackView rack(rig.source, options);
    rack.setSize(1280, 800);
    rack.setVisible(true); // sin ventana: el Rack "se ve" (userSees)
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

    // (1) pantalla de A abierta -> se oculta el Rack entero
    WS234_BEFORE_OPEN(rack, a);
    rack.showPluginScreen(true, a);
    REQUIRE(rack.pluginScreenVisible());
    rack.pluginScreen()->setAutoOpenAllowed(true);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "visible"; }, std::chrono::seconds(30)));
    rack.setVisible(false);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "hidden"; }, std::chrono::seconds(30)));
    rig.settle(500);
    std::cout << "[08] ws234 real Rack oculto: A " << visibilityOf(rig, a) << "/" << frameOf(rig, a) << std::endl;
    // el ojo de B con el Rack oculto no recoloca A
    WS234_BEFORE_OPEN(rack, b);
    rack.toggleFloatingEditor(b);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, b) == "visible"; }, std::chrono::seconds(30)));
    rig.settle(1200);
    std::cout << "[08] ws234 real ojo de B con el Rack oculto: A " << visibilityOf(rig, a) << "/" << frameOf(rig, a)
              << ", B " << visibilityOf(rig, b) << "/" << frameOf(rig, b) << std::endl;
    CHECK(visibilityOf(rig, a) == "hidden");
    rack.floatingEditors().closeAll();
    // al volver a mostrarse, la pantalla reabre su editor como al entrar
    WS234_BEFORE_OPEN(rack, a);
    rack.setVisible(true);
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "visible"; }, std::chrono::seconds(30)));
    std::cout << "[08] ws234 real Rack visible de nuevo: A " << visibilityOf(rig, a) << "/" << frameOf(rig, a)
              << std::endl;
    CHECK(frameOf(rig, a) == "none");

    // (2) defensa: Atrás, y alguien muestra el editor incrustado con la pantalla oculta
    rack.pluginScreen()->close();
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "hidden"; }, std::chrono::seconds(30)));
    rig.settle(500);
    REQUIRE_FALSE(rack.pluginScreenVisible());
    WS234_BEFORE_OPEN(rack, a);
    REQUIRE(rig.source.showEditor(a, EditorFocus{}) == CommandResult::Ok);
    const bool shown = rig.waitFor([&] { return visibilityOf(rig, a) == "visible"; }, std::chrono::seconds(10));
    std::cout << "[08] ws234 real editor incrustado impuesto con la pantalla oculta: visible un momento " << shown
              << std::endl;
    REQUIRE(rig.waitFor([&] { return visibilityOf(rig, a) == "hidden"; }, std::chrono::seconds(10)));
    rig.settle(800);
    std::cout << "[08] ws234 real tras la defensa: A " << visibilityOf(rig, a) << "/" << frameOf(rig, a) << std::endl;
    CHECK(visibilityOf(rig, a) == "hidden");
    (void)rig.source.closeEditor(a);
    (void)rig.source.closeEditor(b);
    (void)rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(20));
}
