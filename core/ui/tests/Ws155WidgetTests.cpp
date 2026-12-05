// WS-155: el ojo («ver el plugin en una ventana flotante») en las tarjetas del Rack y en los nodos de la Cadena, con
// widgets JUCE SIN ventana (nada en el escritorio) sobre MockEngine, que registra las órdenes editor.* tal como las
// vería el motor. Ninguna prueba abre un editor real, una ventana de escritorio ni simula entrada del sistema: los
// toques llaman a los mismos manejadores que un toque real. Las ventanas flotantes se colocan en un área virtual
// (`setAreasOverride`). Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

using Kind = MockEngine::EditorCall::Kind;

struct Rig
{
    /// Táctil necesita una ventana ancha para que el ojo quepa en la tarjeta (ver "ws155 rack: in Touch ...").
    explicit Rig(Density d = Density::Normal, int width = 0, int height = 0)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        engine->setHasEditor(PluginId{4}, false); // el plugin 4 no tiene editor propio; el 3 sí (ids impares)
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width > 0 ? width : (d == Density::Touch ? 1920 : 1366),
                      height > 0 ? height : (d == Density::Touch ? 1080 : 768));
        rack->setVisible(true); // sin ventana: sólo la marca, para que el modo ayuda encuentre el control bajo el toque
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
    }
    PluginCardView* card(PluginId id)
    {
        for (int i = 0; i < rack->columnCount(); ++i)
            if (auto* c = rack->column(i)->cards().cardFor(id))
                return c;
        return nullptr;
    }
    [[nodiscard]] std::vector<PluginId> pluginsWithEditor() const
    {
        std::vector<PluginId> out;
        for (const auto& c : engine->state().channels)
            for (const auto& s : c.slots)
                if (engine->pluginDetail(s.id).hasEditor)
                    out.push_back(s.id);
        return out;
    }
    int count(Kind kind, std::optional<PluginId> plugin = std::nullopt) const
    {
        int n = 0;
        for (const auto& c : engine->editorCalls())
            n += c.kind == kind && (!plugin || c.plugin == *plugin) ? 1 : 0;
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos, bool down = true)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            down ? juce::ModifierKeys::leftButtonModifier : juce::ModifierKeys(), 1.0f, 0.0f, 0.0f,
                            0.0f, 0.0f, &c, &c, now, pos.toFloat(), now, 1, false);
}

const std::vector<Density> kDensities = {Density::Normal, Density::Touch};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws155 rack: every card with a plugin shows an eye that is a full touch target",
                 "[ws155][widget][rack]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        r.rack->showMode(Mode::Rack);
        int cards = 0;
        for (int i = 0; i < r.rack->columnCount(); ++i)
            for (const auto& slot : r.rack->column(i)->view().slots)
            {
                auto* card = r.card(slot.id);
                REQUIRE(card != nullptr);
                if (!card->isVisible())
                    continue;
                ++cards;
                const auto layout = card->layout();
                INFO("plugin " << slot.id.value << " densidad " << (d == Density::Touch ? "tactil" : "normal")
                               << " ancho de tarjeta " << card->getWidth() << " textMin " << card->metrics().textMin
                               << " ctl " << card->metrics().ctl << " modelo.eye "
                               << static_cast<int>(card->model().eye) << " form " << static_cast<int>(card->form()));
                REQUIRE(layout.eyeVisible);
                CHECK(card->eyeButton().isVisible());
                const int ctl = card->metrics().ctl;
                CHECK(layout.eye.getWidth() >= ctl);
                CHECK(layout.eye.getHeight() >= ctl);
                // Sin solapes con la celda del nombre y la del bypass (WS-180 b: tres celdas, sin «...»)
                CHECK_FALSE(layout.eye.intersects(layout.name));
                CHECK_FALSE(layout.eye.intersects(layout.bypass));
                CHECK_FALSE(layout.eye.intersects(layout.text));
                CHECK(layout.name.getWidth() >= eyeTextMin(card->metrics().textMin));
                CHECK(card->getLocalBounds().contains(layout.eye));
                CHECK(card->eyeButton().getBounds() == layout.eye);
            }
        CHECK(cards >= 3);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws155 rack: one touch opens the floating editor and another closes it, staying in the mode",
                 "[ws155][widget][rack]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        r.rack->showMode(Mode::Rack);
        const auto id = PluginId{3};
        auto* card = r.card(id);
        REQUIRE(card != nullptr);
        REQUIRE(card->model().eye == EyeStatus::Closed);
        CHECK_FALSE(card->eyeButton().isToggled());
        const auto modeBefore = r.rack->currentMode();
        const auto openCalls = r.count(Kind::Open, id);

        card->eyeButton().onClick(); // el toque
        CHECK(r.rack->floatingCount() == 1);
        CHECK(r.rack->floatingEditors().contains(id));
        CHECK(r.count(Kind::Open, id) == openCalls + 1);
        // Mismo camino que «Flotante»: ventana con marco nativo, tamaño natural y fit none
        const auto& call = r.engine->editorCalls().back();
        REQUIRE(call.kind == Kind::Open);
        CHECK(call.plugin == id);
        CHECK(call.placement.frame == EditorFrame::Native);
        CHECK(call.placement.width == 0);
        CHECK(call.placement.height == 0);
        CHECK_FALSE(call.placement.fullscreen);
        CHECK(r.engine->pluginDetail(id).editor == EditorStatus::Visible);
        // Sin cambiar de modo ni abrir la pantalla del plugin
        CHECK(r.rack->currentMode() == modeBefore);
        CHECK_FALSE(r.rack->pluginScreenVisible());
        // El ojo queda en ámbar (encendido) y la tarjeta lo dice
        card = r.card(id);
        CHECK(card->model().eye == EyeStatus::Open);
        CHECK(card->eyeButton().isToggled());
        CHECK(card->eyeButton().getTitle().contains("Cerrar"));

        card->eyeButton().onClick(); // el segundo toque la cierra
        CHECK(r.rack->floatingCount() == 0);
        CHECK(r.count(Kind::Close, id) == 1);
        CHECK(r.engine->pluginDetail(id).editor == EditorStatus::Closed);
        CHECK(card->model().eye == EyeStatus::Closed);
        CHECK_FALSE(card->eyeButton().isToggled());
        CHECK(r.rack->currentMode() == modeBefore);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws155 rack: the eye asks for the foreground exactly like the Flotante button does",
                 "[ws155][widget][rack]")
{
    Rig r;
    r.rack->showMode(Mode::Rack);
    r.rack->floatingEditors().setForegroundRequests(false); // las capturas y pruebas nunca piden el primer plano
    r.card(PluginId{3})->eyeButton().onClick();
    REQUIRE(r.count(Kind::Open, PluginId{3}) == 1);
    CHECK_FALSE(r.engine->editorCalls().back().focus.bringToFront);

    Rig r2;
    r2.rack->showMode(Mode::Rack);
    r2.card(PluginId{3})->eyeButton().onClick(); // como el toque de «Flotante»: `fromTouch` = true
    CHECK(r2.engine->editorCalls().back().focus.bringToFront);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws155 rack: several windows at once, the saved position, and Close all restores every eye",
                 "[ws155][widget][rack]")
{
    Rig r;
    r.rack->showMode(Mode::Rack);
    const auto ids = r.pluginsWithEditor();
    REQUIRE(ids.size() >= 3);
    r.engine->setEditorNaturalSize(ids[0], 900, 600); // sin tamaño la posición no se guarda (como el motor real)
    for (std::size_t i = 0; i < 3; ++i)
        r.card(ids[i])->eyeButton().onClick();
    CHECK(r.rack->floatingCount() == 3);
    for (std::size_t i = 0; i < 3; ++i)
    {
        CHECK(r.card(ids[i])->model().eye == EyeStatus::Open);
        CHECK(r.card(ids[i])->eyeButton().isToggled());
    }
    // Cerrar una no toca las otras
    r.card(ids[1])->eyeButton().onClick();
    CHECK(r.rack->floatingCount() == 2);
    CHECK(r.card(ids[0])->eyeButton().isToggled());
    CHECK_FALSE(r.card(ids[1])->eyeButton().isToggled());
    CHECK(r.card(ids[2])->eyeButton().isToggled());

    // La posición se recuerda por plugin: se mueve la ventana, se cierra con el ojo y al reabrir vuelve donde estaba
    r.engine->simulateEditorMoved(ids[0], 640, 300);
    r.rack->floatingEditors().refresh(true);
    r.card(ids[0])->eyeButton().onClick(); // cierra
    r.card(ids[0])->eyeButton().onClick(); // abre otra vez
    const auto& again = r.engine->editorCalls().back();
    REQUIRE(again.kind == Kind::Open);
    CHECK(again.placement.x == 640);
    CHECK(again.placement.y == 300);

    // «Cerrar todas»: ningún ojo queda encendido (quedaban abiertas la 0, reabierta, y la 2)
    CHECK(r.rack->closeAllFloatingWindows() == 2);
    for (std::size_t i = 0; i < 3; ++i)
    {
        CHECK(r.card(ids[i])->model().eye == EyeStatus::Closed);
        CHECK_FALSE(r.card(ids[i])->eyeButton().isToggled());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws155 rack: when the user closes the window with its own X the eye goes back to normal",
                 "[ws155][widget][rack]")
{
    Rig r;
    r.rack->showMode(Mode::Rack);
    const auto id = PluginId{3};
    r.card(id)->eyeButton().onClick();
    REQUIRE(r.card(id)->eyeButton().isToggled());
    r.engine->simulateEditorClosedByUser(id, true);
    r.rack->floatingEditors().refresh(true);
    CHECK_FALSE(r.rack->floatingEditors().contains(id));
    CHECK(r.card(id)->model().eye == EyeStatus::Closed);
    CHECK_FALSE(r.card(id)->eyeButton().isToggled());
    // Y se puede volver a abrir
    r.card(id)->eyeButton().onClick();
    CHECK(r.rack->floatingEditors().contains(id));
}

TEST_CASE_METHOD(JuceFixture, "ws155 rack: a plugin without its own editor has a dimmed eye that sends nothing",
                 "[ws155][widget][rack]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        r.rack->showMode(Mode::Rack);
        auto* card = r.card(PluginId{4});
        REQUIRE(card != nullptr);
        CHECK(card->model().eye == EyeStatus::NoEditor);
        CHECK_FALSE(card->eyeButton().isEnabled());
        CHECK(card->eyeButton().isVisible()); // se ve atenuado, no desaparece
        CHECK(help::idOf(card->eyeButton()) == "plugin.eye-noeditor");
        CHECK(help::textFor(&card->eyeButton()).contains("no tiene editor propio"));
        const auto before = r.engine->editorCalls().size();
        // Un toque sobre un ojo atenuado no hace nada (mouseDown/mouseUp llegan al botón y los ignora)
        auto& eye = card->eyeButton();
        const auto centre = eye.getLocalBounds().getCentre();
        eye.mouseDown(mouseAt(eye, centre));
        eye.mouseUp(mouseAt(eye, centre, false));
        CHECK(r.engine->editorCalls().size() == before);
        CHECK(r.rack->floatingCount() == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws155 rack: the eye of a missing plugin is unavailable, not open-able",
                 "[ws155][widget][rack]")
{
    // Un slot ausente: la tarjeta lo trata como fallido
    SlotView missing;
    missing.id = PluginId{900};
    missing.label = "Falta";
    missing.missing = true;
    CardContext context;
    const auto model = makeCardModel(missing, context);
    CHECK(model.eye == EyeStatus::Unavailable);
    // Con la ventana abierta, el ojo sigue siendo el de cerrar
    context.floating = true;
    CHECK(makeCardModel(missing, context).eye == EyeStatus::Open);
    // Una tarjeta sin ojo (galería) no lo enseña
    context.floating = false;
    context.eye = false;
    CHECK(makeCardModel(missing, context).eye == EyeStatus::Hidden);
}

// WS-180 (b): sustituye a «the eye never takes the thumbnail away» (la miniatura del editor ya no se enseña en el
// módulo).
TEST_CASE_METHOD(JuceFixture, "ws155 rack: the eye and the sketch never overlap and the eye never loses its cell",
                 "[ws155][widget][rack]")
{
    for (const auto d : kDensities)
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        PluginCardModel model;
        model.name = "Pro-Q 4";
        model.format = "VST3";
        model.family = PluginFamily::EqFilter;
        model.eye = EyeStatus::Closed;
        card.setModel(model);
        int widthsWithBoth = 0;
        for (int width = 260; width <= 520;
             width += 4) // WS-180 (b): con la identidad, el ojo exige >= 240 px en Táctil
        {
            card.setSize(width, card.metrics().cardFull);
            const auto l = card.layout();
            INFO("ancho " << width);
            REQUIRE(l.eyeVisible);
            CHECK(l.bypass.getWidth() >= card.metrics().ctl);
            if (!l.sketch.isEmpty())
            {
                ++widthsWithBoth;
                CHECK_FALSE(l.sketch.intersects(l.eye));
                CHECK_FALSE(l.sketch.intersects(l.bypass));
            }
        }
        CHECK(widthsWithBoth > 0);
    }
}

// WS-180 (b), ronda 3: en Táctil a 1366 px el mini-panel no cabe, así que el toque en el nombre abre directamente la
// pantalla y la columna de identidad (redundante) cede su sitio al ojo: LED + nombre + ojo, con el ojo visible y
// tocable.
TEST_CASE_METHOD(JuceFixture,
                 "ws155 rack: in Touch at 1366 px the eye fits (identity yields) and the name opens the screen",
                 "[ws155][widget][rack]")
{
    Rig r(Density::Touch, 1366, 768);
    r.rack->showMode(Mode::Rack);
    auto* card = r.card(PluginId{3});
    REQUIRE(card != nullptr);
    const auto layout = card->layout();
    INFO("ancho de tarjeta " << card->getWidth());
    CHECK(card->nameOpensScreen());
    CHECK(layout.eyeVisible);
    CHECK(card->eyeButton().isVisible());
    CHECK(layout.eye.getWidth() >= card->metrics().ctl);
    CHECK(layout.eye.getHeight() >= card->metrics().ctl);
    CHECK(layout.bypass.getWidth() >= card->metrics().ctl);
    CHECK(layout.identity.isEmpty()); // LED + nombre + ojo
    CHECK(layout.name.getWidth() >= eyeTextMin(card->metrics().textMin));
    CHECK(card->eyeButton().isEnabled());
    // El ojo se toca: abre la ventana flotante
    card->eyeButton().onClick();
    CHECK(r.rack->floatingEditors().contains(PluginId{3}));
    card->eyeButton().onClick();
    // Un toque en cualquier punto del nombre abre la pantalla del plugin (el mini-panel no cabe)
    REQUIRE_FALSE(r.rack->pluginScreenVisible());
    card = r.card(PluginId{3});
    const auto centre = card->layout().name.getCentre();
    card->mouseDown(mouseAt(*card, centre));
    card->mouseUp(mouseAt(*card, centre, false));
    CHECK(r.rack->pluginScreenVisible());
}

// WS-180 (b): reescrito para el módulo de tres celdas (nombre, bypass, ojo; sin «...»).
TEST_CASE_METHOD(JuceFixture,
                 "ws155 rack: space priority is name, bypass and then the eye, which hides last of the optional cells",
                 "[ws155][widget][rack]")
{
    for (const auto d : kDensities)
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        PluginCardModel model;
        model.name = "Pro-Q 4";
        model.format = "VST3";
        model.eye = EyeStatus::Closed;
        card.setModel(model);
        const auto& m = card.metrics();
        int hiddenAt = 0;
        for (int width = 420; width >= 90; width -= 2)
        {
            card.setSize(width, m.cardFull);
            const auto l = card.layout();
            // El bypass siempre está y cabe; el nombre nunca baja de lo mínimo mientras el ojo se vea
            CHECK(l.bypass.getWidth() >= m.ctl);
            CHECK(l.bypass.getRight() <= width);
            if (l.eyeVisible)
            {
                CHECK(l.name.getWidth() >= eyeTextMin(m.textMin));
                CHECK_FALSE(l.eye.intersects(l.bypass));
                CHECK(l.eye.getX() >= l.name.getRight());
                CHECK(hiddenAt == 0); // una vez oculto no reaparece al estrechar más
            }
            else if (hiddenAt == 0)
                hiddenAt = width;
            CHECK(l.bypass.getX() >= 0);
        }
        INFO("ancho en el que el ojo se oculta: " << hiddenAt);
        CHECK(hiddenAt > 0);
        // Anchos mínimos: la tarjeta de un Rack de 5 canales a 1366 px mide 219 px en Normal y 202 en Táctil. Con tres
        // celdas el ojo cabe en las dos densidades con holgura (con la tarjeta de la v2 no cabía en Táctil).
        const int needed = hiddenAt + 4;
        INFO("ancho de tarjeta mínimo con ojo: " << needed);
        // Con el mini-panel disponible la identidad es obligatoria: Normal cabe en 219 px; Táctil necesita 240 px. (Si
        // el toque en el nombre abre la pantalla, el ojo va antes que la identidad: ver el caso de Táctil a 1366 px.)
        CHECK(needed <= (d == Density::Normal ? 219 : 250));
        if (d == Density::Touch)
            CHECK(needed > 202);
        // Con el ojo oculto la tarjeta es la de siempre (mismo texto y bypass que sin ojo)
        PluginCard plain;
        plain.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        model.eye = EyeStatus::Hidden;
        plain.setModel(model);
        card.setSize(hiddenAt, m.cardFull);
        plain.setSize(hiddenAt, m.cardFull);
        CHECK(card.layout().bypass == plain.layout().bypass);
        CHECK(card.layout().text == plain.layout().text);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws155 help: the eye has its text in every state and help mode explains it without opening anything",
                 "[ws155][widget][help]")
{
    for (const auto id : {"plugin.eye", "plugin.eye-noeditor", "plugin.eye-unavailable"})
    {
        const auto* entry = help::find(id);
        REQUIRE(entry != nullptr);
        CHECK(entry->text.size() >= 40);
    }
    const std::string base(help::find("plugin.eye")->text);
    CHECK(base.find("ventana flotante") != std::string::npos);
    CHECK(base.find("cerrarla") != std::string::npos);
    CHECK(base.find("ámbar") != std::string::npos);
    const std::string unavailable(help::find("plugin.eye-unavailable")->text);
    CHECK(unavailable.find("falta") != std::string::npos);

    for (const auto d : kDensities)
    {
        Rig r(d);
        r.rack->showMode(Mode::Rack);
        auto* card = r.card(PluginId{3});
        REQUIRE(card != nullptr);
        auto& eye = card->eyeButton();
        CHECK(help::textFor(&eye) == juce::String::fromUTF8(base.c_str()));

        r.rack->setHelpMode(true);
        auto& layer = r.rack->helpLayer();
        const auto centre = r.rack->getLocalArea(&eye, eye.getLocalBounds()).getCentre();
        REQUIRE(layer.hitTest(centre.x, centre.y)); // la capa se queda con el toque
        const auto callsBefore = r.engine->editorCalls().size();
        layer.mouseDown(mouseAt(layer, centre));
        layer.mouseUp(mouseAt(layer, centre, false));
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleText() == help::textFor(&eye));
        CHECK(r.engine->editorCalls().size() == callsBefore); // no abrió nada
        CHECK(r.rack->floatingCount() == 0);
        r.rack->setHelpMode(false);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws155 chain: every plugin node has an eye below the menu button that toggles its window",
                 "[ws155][widget][chain]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        r.rack->showMode(Mode::Chain);
        REQUIRE(r.rack->chainVisible());
        auto* chain = r.rack->chainView();
        REQUIRE(chain != nullptr);
        auto& canvas = chain->canvas();
        const auto ctl = controlHeight(d);
        int plugins = 0;
        for (const auto& node : chain->state().nodes)
        {
            if (node.kind != ChainNodeKind::Plugin)
            {
                CHECK(canvas.eyeFor(node.id) == nullptr); // entrada, suma, envío y salida no llevan ojo
                continue;
            }
            ++plugins;
            auto* eye = canvas.eyeFor(node.id);
            REQUIRE(eye != nullptr);
            const auto* box = canvas.geometry().find(node.id);
            REQUIRE(box != nullptr);
            CHECK(eye->getWidth() >= ctl);
            CHECK(eye->getHeight() >= ctl);
            // WS-180 (d): columna derecha del módulo, «...» arriba y el ojo debajo (antes: a su izquierda)
            CHECK(eye->getX() == box->menuButton.x);
            CHECK(eye->getY() >= box->menuButton.bottom());
            CHECK(eye->getX() >= box->rect.x);
            CHECK(canvas.eyeStatusOf(node.id) != EyeStatus::Hidden);
        }
        REQUIRE(plugins >= 1);

        // Un toque abre, otro cierra; no cambia el modo, la selección ni el zoom
        PluginId target;
        NodeId targetNode;
        for (const auto& node : chain->state().nodes)
            if (node.kind == ChainNodeKind::Plugin && r.engine->pluginDetail(node.plugin).hasEditor)
            {
                target = node.plugin;
                targetNode = node.id;
                break;
            }
        REQUIRE(target.isValid());
        chain->selectNode(targetNode);
        const auto selected = chain->selectedNode();
        const auto zoom = chain->zoomLevel();
        auto* eye = canvas.eyeFor(targetNode);
        REQUIRE(eye != nullptr);
        CHECK_FALSE(eye->isToggled());
        eye->onClick();
        CHECK(r.rack->floatingEditors().contains(target));
        CHECK(r.engine->pluginDetail(target).editor == EditorStatus::Visible);
        CHECK(r.rack->currentMode() == Mode::Chain);
        CHECK(r.rack->chainVisible());
        CHECK(chain->selectedNode() == selected);
        CHECK(chain->zoomLevel() == zoom);
        CHECK_FALSE(chain->connecting()); // sin borrador, el ojo tampoco arma nada
        eye = canvas.eyeFor(targetNode);
        REQUIRE(eye != nullptr);
        CHECK(eye->isToggled()); // ámbar
        CHECK(canvas.eyeStatusOf(targetNode) == EyeStatus::Open);
        eye->onClick();
        CHECK_FALSE(r.rack->floatingEditors().contains(target));
        CHECK(r.engine->pluginDetail(target).editor == EditorStatus::Closed);
        CHECK_FALSE(canvas.eyeFor(targetNode)->isToggled());
        CHECK(chain->selectedNode() == selected);
        CHECK_FALSE(chain->connecting());

        // WS-180 (d): con una conexion armada el ojo no abre la ventana; el toque hace lo que hacia el cuerpo (conecta
        // o cancela). Sin borrador, el estado de conexion no cambia al tocarlo (comprobado arriba).
        const auto windows = r.rack->floatingCount();
        chain->tapOutPort(targetNode);
        REQUIRE(chain->connecting());
        canvas.eyeFor(targetNode)->onClick();
        CHECK(r.rack->floatingCount() == windows);
        CHECK_FALSE(chain->connecting());
        CHECK(chain->selectedNode() == targetNode);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws155 chain: the Rack and the Chain share the source of truth for the open state",
                 "[ws155][widget][chain]")
{
    Rig r;
    r.rack->showMode(Mode::Rack);
    const auto id = PluginId{3};
    r.card(id)->eyeButton().onClick(); // se abre desde el Rack
    r.rack->showMode(Mode::Chain);
    auto* chain = r.rack->chainView();
    REQUIRE(chain != nullptr);
    const auto node = makeNodeId(NodeSpace::Plugin, id.value);
    // El canal mostrado por la Cadena puede ser otro: se busca el canal del plugin
    for (const auto& c : r.engine->state().channels)
        for (const auto& s : c.slots)
            if (s.id == id)
                chain->setChannel(c.id);
    REQUIRE(chain->canvas().eyeFor(node) != nullptr);
    CHECK(chain->canvas().eyeFor(node)->isToggled());
    // La cierra la Cadena y el Rack lo refleja
    chain->canvas().eyeFor(node)->onClick();
    r.rack->showMode(Mode::Rack);
    CHECK_FALSE(r.card(id)->eyeButton().isToggled());
    CHECK(r.rack->floatingCount() == 0);
    // «Cerrar todas» apaga también el ojo de la Cadena
    r.card(id)->eyeButton().onClick();
    r.rack->showMode(Mode::Chain);
    REQUIRE(chain->canvas().eyeFor(node)->isToggled());
    CHECK(r.rack->closeAllFloatingWindows() == 1);
    CHECK_FALSE(chain->canvas().eyeFor(node)->isToggled());
}

TEST_CASE_METHOD(JuceFixture, "ws155 chain: the overview hides the eyes and the node without editor has a dimmed one",
                 "[ws155][widget][chain]")
{
    Rig r;
    r.rack->showMode(Mode::Chain);
    auto* chain = r.rack->chainView();
    REQUIRE(chain != nullptr);
    for (const auto& c : r.engine->state().channels)
        for (const auto& s : c.slots)
            if (s.id == PluginId{4})
                chain->setChannel(c.id);
    const auto node = makeNodeId(NodeSpace::Plugin, 4);
    auto* eye = chain->canvas().eyeFor(node);
    REQUIRE(eye != nullptr);
    CHECK(chain->canvas().eyeStatusOf(node) == EyeStatus::NoEditor);
    CHECK_FALSE(eye->isEnabled());
    CHECK(help::idOf(*eye) == "plugin.eye-noeditor");

    // Vista general (zoom < 100 %): no se ofrecen controles, tampoco el ojo
    chain->canvas().setZoom(0.5);
    CHECK(chain->canvas().eyeFor(node) == nullptr);
    chain->canvas().setZoom(1.0);
    CHECK(chain->canvas().eyeFor(node) != nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws155 chain: help mode explains the eye of a node and opens nothing",
                 "[ws155][widget][help][chain]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        r.rack->showMode(Mode::Chain);
        auto* chain = r.rack->chainView();
        REQUIRE(chain != nullptr);
        PluginId target;
        for (const auto& node : chain->state().nodes)
            if (node.kind == ChainNodeKind::Plugin && r.engine->pluginDetail(node.plugin).hasEditor)
            {
                target = node.plugin;
                break;
            }
        REQUIRE(target.isValid());
        auto* eye = chain->canvas().eyeFor(makeNodeId(NodeSpace::Plugin, target.value));
        REQUIRE(eye != nullptr);
        r.rack->setHelpMode(true);
        auto& layer = r.rack->helpLayer();
        const auto centre = r.rack->getLocalArea(eye, eye->getLocalBounds()).getCentre();
        REQUIRE(layer.hitTest(centre.x, centre.y));
        layer.mouseDown(mouseAt(layer, centre));
        layer.mouseUp(mouseAt(layer, centre, false));
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleText() == help::textFor(eye));
        CHECK(layer.bubbleText().contains("ventana flotante"));
        CHECK(r.rack->floatingCount() == 0);
        CHECK(r.count(Kind::Open) == 0);
        r.rack->setHelpMode(false);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws155 floating editors: toggle opens, closes and refuses what cannot open",
                 "[ws155][widget][float]")
{
    Rig r;
    auto& floats = r.rack->floatingEditors();
    CHECK(floats.toggle(PluginId{3}, true) == FloatingEditors::ToggleResult::Opened);
    CHECK(floats.contains(PluginId{3}));
    CHECK(floats.toggle(PluginId{3}, true) == FloatingEditors::ToggleResult::Closed);
    CHECK_FALSE(floats.contains(PluginId{3}));
    // Sin editor propio y plugin inexistente: rechazado, no cambia nada
    CHECK(floats.toggle(PluginId{4}, true) == FloatingEditors::ToggleResult::Refused);
    CHECK(floats.toggle(PluginId{999}, true) == FloatingEditors::ToggleResult::Refused);
    CHECK(floats.count() == 0);
}

// ---- QA (H1): un caso por estado, en el Rack y en la Cadena
// ----------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws155 states: loading, failed and inactive plugins have an unavailable eye in Rack and Chain",
                 "[ws155][widget][chain][rack]")
{
    struct Case
    {
        const char* name;
        SlotInstance instance;
    };
    const Case cases[] = {
        {"cargando", SlotInstance::Loading}, {"fallido", SlotInstance::LoadFailed}, {"inactivo", SlotInstance::None}};
    for (const auto d : kDensities)
        for (const auto& c : cases)
        {
            INFO(c.name << (d == Density::Touch ? " tactil" : " normal"));
            Rig r(d);
            const auto id = PluginId{3};
            r.rack->showMode(Mode::Rack);
            REQUIRE(r.card(id)->model().eye == EyeStatus::Closed);
            r.engine->setSlotInstance(id, c.instance);
            // Rack
            CHECK(r.card(id)->model().eye == EyeStatus::Unavailable);
            if (r.card(id)->eyeButton().isVisible())
                CHECK_FALSE(r.card(id)->eyeButton().isEnabled());
            // Cadena
            r.rack->showMode(Mode::Chain);
            auto* chain = r.rack->chainView();
            REQUIRE(chain != nullptr);
            for (const auto& ch : r.engine->state().channels)
                for (const auto& s : ch.slots)
                    if (s.id == id)
                        chain->setChannel(ch.id);
            chain->refresh();
            const auto node = makeNodeId(NodeSpace::Plugin, id.value);
            CHECK(chain->canvas().eyeStatusOf(node) == EyeStatus::Unavailable);
            auto* eye = chain->canvas().eyeFor(node);
            REQUIRE(eye != nullptr);
            CHECK_FALSE(eye->isEnabled());
            CHECK(help::idOf(*eye) == "plugin.eye-unavailable");
            const auto calls = r.engine->editorCalls().size();
            eye->mouseDown(mouseAt(*eye, eye->getLocalBounds().getCentre()));
            eye->mouseUp(mouseAt(*eye, eye->getLocalBounds().getCentre(), false));
            CHECK(r.engine->editorCalls().size() == calls); // no sale ningún editor.open
            CHECK(r.rack->floatingCount() == 0);
        }
}

// ---- QA (H5, H6): tope de 8, rechazo de editor.open y de editor.close
// -------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws155 eye: with 8 windows open the ninth eye warns and stays off",
                 "[ws155][widget][float]")
{
    Rig r;
    r.rack->showMode(Mode::Rack);
    const auto channel = r.engine->state().channels[0].id;
    while (r.engine->session().plugins.size() < 12)
        REQUIRE(r.engine->addPlugin(channel, "Plugin nuevo") == CommandResult::Ok);
    std::vector<PluginId> others;
    for (const auto& plugin : r.engine->session().plugins)
    {
        r.engine->setHasEditor(plugin.id, true);
        if (plugin.id != PluginId{3} && others.size() < 8)
            others.push_back(plugin.id);
    }
    auto& floats = r.rack->floatingEditors();
    for (const auto id : others)
        REQUIRE(floats.open(id, false) == FloatingEditors::OpenResult::Opened);
    REQUIRE(floats.set().full());
    juce::String status;
    floats.onStatus = [&](const juce::String& s, NoticeClass) { status = s; };
    auto* card = r.card(PluginId{3});
    REQUIRE(card != nullptr);
    const auto opens = r.count(Kind::Open);
    card->eyeButton().onClick();
    CHECK(status.contains("8 ventanas")); // lo que ve el usuario
    CHECK_FALSE(floats.contains(PluginId{3}));
    CHECK(r.count(Kind::Open) == opens); // no sale editor.open
    CHECK(card->model().eye == EyeStatus::Closed);
    CHECK_FALSE(card->eyeButton().isToggled());
    CHECK(floats.count() == 8);
}

TEST_CASE_METHOD(JuceFixture, "ws155 eye: an editor.open rejected by the engine leaves the eye off",
                 "[ws155][widget][float]")
{
    for (const auto d : kDensities)
    {
        Rig r(d);
        r.rack->showMode(Mode::Rack);
        const auto id = PluginId{3};
        r.engine->setRejectEditorOpen(id, "El plugin no puede abrir su editor");
        r.card(id)->eyeButton().onClick();
        CHECK(r.count(Kind::Open, id) == 1); // la orden salió y el motor la rechazó
        CHECK_FALSE(r.rack->floatingEditors().contains(id));
        CHECK(r.card(id)->model().eye == EyeStatus::Closed);
        CHECK_FALSE(r.card(id)->eyeButton().isToggled());
        // Rack y Cadena coinciden
        r.rack->showMode(Mode::Chain);
        auto* chain = r.rack->chainView();
        REQUIRE(chain != nullptr);
        for (const auto& ch : r.engine->state().channels)
            for (const auto& s : ch.slots)
                if (s.id == id)
                    chain->setChannel(ch.id);
        auto* eye = chain->canvas().eyeFor(makeNodeId(NodeSpace::Plugin, id.value));
        REQUIRE(eye != nullptr);
        CHECK_FALSE(eye->isToggled());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws155 eye: an editor.close rejected by the engine keeps the window counted as open",
                 "[ws155][widget][float]")
{
    Rig r;
    r.rack->showMode(Mode::Rack);
    const auto id = PluginId{3};
    auto& floats = r.rack->floatingEditors();
    r.card(id)->eyeButton().onClick();
    REQUIRE(floats.contains(id));
    juce::String status;
    floats.onStatus = [&](const juce::String& s, NoticeClass) { status = s; };
    r.engine->setRejectEditorClose(id, true);
    r.card(id)->eyeButton().onClick(); // el motor rechaza editor.close
    CHECK(r.count(Kind::Close, id) == 1);
    CHECK(floats.contains(id)); // la ventana sigue viva y sigue contando
    CHECK(r.engine->pluginDetail(id).editor == EditorStatus::Visible);
    CHECK(r.card(id)->model().eye == EyeStatus::Open);
    CHECK(r.card(id)->eyeButton().isToggled()); // ámbar: no miente
    CHECK(status.contains("sigue abierta"));
    CHECK(floats.toggle(id, true) == FloatingEditors::ToggleResult::Refused);
    // «Cerrar todas» tampoco la da por cerrada
    CHECK(r.rack->closeAllFloatingWindows() == 0);
    CHECK(floats.contains(id));
    // Cuando el motor deja de rechazar, el siguiente toque la cierra
    r.engine->setRejectEditorClose(id, false);
    r.card(id)->eyeButton().onClick();
    CHECK_FALSE(floats.contains(id));
    CHECK(r.engine->pluginDetail(id).editor == EditorStatus::Closed);
    CHECK_FALSE(r.card(id)->eyeButton().isToggled());
}

// ---- QA (H2) de WS-155, sustituido por WS-180 (b): ya no hay botón «...» junto al ojo. En los tamaños de ventana de
// siempre (Normal y Táctil, 1366 y 1920) todas las tarjetas visibles llevan el ojo y el nombre conserva su mínimo.
TEST_CASE_METHOD(JuceFixture,
                 "ws155 rack: every visible module keeps the eye and the name minimum at the usual window sizes",
                 "[ws155][widget][rack]")
{
    struct Size
    {
        Density d;
        int w, h;
    };
    const Size sizes[] = {{Density::Normal, 1366, 768},
                          {Density::Normal, 1920, 1080},
                          {Density::Touch, 1366, 768},
                          {Density::Touch, 1920, 1080}};
    for (const auto& s : sizes)
    {
        Rig r(s.d, s.w, s.h);
        r.rack->showMode(Mode::Rack);
        int cards = 0;
        for (int i = 0; i < r.rack->columnCount(); ++i)
            for (const auto& slot : r.rack->column(i)->view().slots)
            {
                auto* card = r.card(slot.id);
                if (card == nullptr || !card->isVisible())
                    continue;
                ++cards;
                INFO((s.d == Density::Touch ? "tactil " : "normal ")
                     << s.w << " ancho de tarjeta " << card->getWidth());
                // Ronda 3: el ojo cabe en los cuatro tamaños (en Táctil a 1366 la identidad es redundante y cede)
                if (card->nameOpensScreen() || s.d == Density::Normal || card->getWidth() >= 240)
                    CHECK(card->layout().eyeVisible);
                if (!card->nameOpensScreen())
                    CHECK(card->layout().identity.getWidth() >= card->metrics().ctl);
                if (card->layout().eyeVisible)
                    CHECK(card->layout().name.getWidth() >= eyeTextMin(card->metrics().textMin));
            }
        CHECK(cards >= 3);
    }
}
