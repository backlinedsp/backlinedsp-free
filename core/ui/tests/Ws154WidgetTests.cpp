// WS-154: ayuda emergente y modo ayuda («?»), con widgets JUCE sin ventana (nada en el escritorio) sobre MockEngine.
// Cubre: (1) el test de cobertura, que recorre el árbol de componentes de cada modo, en Normal y en Táctil, y falla si
// un control visible no tiene ayuda; (2) la burbuja de ayuda como componente de la propia vista (nunca una ventana de
// escritorio: se comprueba que el número de componentes de escritorio no cambia); (3) el modo ayuda, que no ejecuta la
// acción del control; (4) que la burbuja se aparta del hueco del editor acoplado. Las pulsaciones llaman a los mismos
// manejadores que un toque; nunca hay entrada simulada del sistema. Nombres de TEST_CASE sólo ASCII.
// WS-160: lo mismo para las capas de la ventana principal (Ajustes, paleta, emparejado, cierre y franja de conexión)
// sobre AppShell, y el despacho real del toque (`getComponentAt`) a PÁNICO en modo ayuda.

#include "AlertsProbe.h"
#include "Ws087Support.h"

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768,
                 MockScenario scenario = MockScenario::Demo)
    {
        std::string error;
        const bool ok =
            MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, EditionLimits::unlimited(), engine, error);
        INFO(error);
        REQUIRE(ok);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca de visible, para que getComponentAt recorra el árbol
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

/// Rectángulo de `c` que se ve de verdad dentro de `root` (recortado por todos sus ancestros), vacío si algún ancestro
/// está oculto o `c` queda fuera de la ventana.
juce::Rectangle<int> visibleIn(juce::Component& root, juce::Component& c)
{
    auto r = c.getLocalBounds();
    const juce::Component* p = &c;
    while (p != &root)
    {
        if (!p->isVisible() || p->getParentComponent() == nullptr)
            return {};
        auto* parent = p->getParentComponent();
        r = (r + p->getPosition()).getIntersection(parent->getLocalBounds());
        p = parent;
    }
    return r;
}

/// Lo único que el recorrido no cuenta como control (la lista completa de excepciones): las barras de desplazamiento y
/// los Viewport (contenedores), la propia capa de ayuda y las zonas de ayuda sin pintado. Las capas de la ventana
/// principal (Ajustes, paleta de comandos, emparejado, cierre y franja de conexión) no cuelgan del Rack y quedan fuera
/// del recorrido; la tira lineal antigua (ChainStrip) ya no la usa el producto.
/// ¿Es un control con el que el usuario interactúa? Por tipo (los widgets de la app), por `isInteractive` (v2) y por el
/// rol de accesibilidad (botón, interruptor, deslizador, texto editable, pestaña...).
bool isControl(juce::Component& c)
{
    if (dynamic_cast<HelpLayer*>(&c) != nullptr || dynamic_cast<HelpZone*>(&c) != nullptr)
        return false;
    if (dynamic_cast<juce::ScrollBar*>(&c) != nullptr || dynamic_cast<juce::Viewport*>(&c) != nullptr)
        return false;
    if (dynamic_cast<juce::TextEditor*>(&c) != nullptr || dynamic_cast<juce::Button*>(&c) != nullptr ||
        dynamic_cast<juce::Slider*>(&c) != nullptr || dynamic_cast<juce::ComboBox*>(&c) != nullptr)
        return true;
    if (auto* d = dynamic_cast<DesignComponent*>(&c); d != nullptr && d->isInteractive())
        return true;
    if (dynamic_cast<WsButton*>(&c) != nullptr || dynamic_cast<StateToggle*>(&c) != nullptr ||
        dynamic_cast<ConfirmButton*>(&c) != nullptr || dynamic_cast<NumberStepper*>(&c) != nullptr)
        return true;
    // Un componente final que pide el foco del teclado es algo que se opera (un contenedor lo pide a veces, pero tiene
    // hijos).
    if (c.getWantsKeyboardFocus() && c.getNumChildComponents() == 0)
        return true;
    if (c.isAccessible())
        if (auto* h = c.getAccessibilityHandler())
        {
            using R = juce::AccessibilityRole;
            switch (h->getRole())
            {
            case R::button:
            case R::toggleButton:
            case R::radioButton:
            case R::slider:
            case R::comboBox:
            case R::editableText:
            case R::menuItem:
                return true;
            default:
                break;
            }
        }
    return false;
}

std::string describe(juce::Component& c)
{
    return std::string(typeid(c).name()) + " \"" + c.getTitle().toStdString() + "\"";
}

struct Coverage
{
    int controls = 0;
    int withHelp = 0;
    std::vector<std::string> missing;
    std::set<std::string> ids;
    std::set<std::string> inherited; ///< controles sin ayuda propia que usan la de un ascendiente: "tipo -> id"
};

void walk(juce::Component& root, juce::Component& c, Coverage& out)
{
    for (auto* child : c.getChildren())
    {
        if (!child->isVisible())
            continue;
        walk(root, *child, out);
        if (visibleIn(root, *child).isEmpty() || !isControl(*child))
            continue;
        ++out.controls;
        const auto text = help::textFor(child);
        if (text.isEmpty())
        {
            out.missing.push_back(describe(*child));
            continue;
        }
        ++out.withHelp;
        auto* owner = help::ownerOf(child);
        out.ids.insert(help::idOf(*owner).toStdString());
        if (owner != child)
            out.inherited.insert(std::string(typeid(*child).name()) + " -> " + help::idOf(*owner).toStdString());
    }
}

Coverage measure(RackView& rack)
{
    Coverage out;
    walk(rack, rack, out);
    return out;
}

void requireCoverage(const char* what, const Coverage& cov, int minControls)
{
    INFO(what);
    std::string list;
    for (const auto& m : cov.missing)
        list += "\n  sin ayuda: " + m;
    INFO(list);
    CHECK(cov.missing.empty());
    CHECK(cov.controls >= minControls);
    // Sin ayuda heredada: cada control lleva la suya (los -/+ de los selectores numéricos tienen la propia).
    std::string inheritedList;
    for (const auto& i : cov.inherited)
        inheritedList += "\n  hereda: " + i;
    INFO(inheritedList);
    CHECK(cov.inherited.empty());
    for (const auto& id : cov.ids)
        CHECK(help::find(id) != nullptr);
    std::string inherited;
    for (const auto& i : cov.inherited)
        inherited += "\n    usa la de un ascendiente: " + i;
    WARN("cobertura de ayuda - " << what << ": " << cov.withHelp << " de " << cov.controls << " controles con ayuda"
                                 << inherited);
}

void requireCovered(const char* what, RackView& rack, int minControls)
{
    requireCoverage(what, measure(rack), minControls);
}

/// El recorrido normal y, a continuación, con el modo SHOW activo (algunos controles se atenúan, ninguno pierde su
/// ayuda).
void requireCoveredBoth(const std::string& what, Rig& rig, int minControls)
{
    requireCovered(what.c_str(), *rig.rack, minControls);
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.engine->update(0.1);
    requireCovered((what + " con SHOW").c_str(), *rig.rack, minControls);
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.engine->update(0.1);
}

const std::vector<Density> kDensities = {Density::Normal, Density::Touch};
} // namespace

TEST_CASE("ws154 help: the table is well formed", "[ws154][help]")
{
    std::set<std::string> seen;
    for (const auto& e : help::entries())
    {
        INFO(std::string(e.id));
        CHECK(seen.insert(std::string(e.id)).second);
        const auto text = juce::String::fromUTF8(e.text.data(), static_cast<int>(e.text.size()));
        CHECK(text.length() >= 8);
        CHECK(text.length() <= 320);
        CHECK(!text.contains(juce::String::fromUTF8("\xC3\x83"))); // sin mojibake
        CHECK(!text.contains(juce::String::fromUTF8("\xC3\x82")));
        CHECK(text.endsWithChar('.'));
        CHECK(!text.startsWithChar(' '));
    }
    CHECK(seen.size() >= 150);
    WARN("frases de ayuda en la tabla: " << seen.size());
    CHECK(help::find("mode.help") != nullptr);
    CHECK(help::find("no.existe") == nullptr);
}

TEST_CASE("ws154 help: the cuts counter explains what a cut (xrun) is and where to look", "[ws154][help]")
{
    const auto* top = help::find("topbar.xruns");
    REQUIRE(top != nullptr);
    const std::string text(top->text);
    CHECK(text.find("Cortes de audio (xruns)") != std::string::npos); // el término técnico, una sola vez
    CHECK(text.find("xruns") == text.rfind("xruns"));
    CHECK(text.find("a tiempo") != std::string::npos);
    CHECK(text.find("interfaz de audio") != std::string::npos);
    CHECK(text.find("la causa de cada corte") != std::string::npos); // WS-153 (c): tocarlo abre el panel
}

TEST_CASE("ws154 coverage: top bar and mode bar", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Rack);
        requireCoveredBoth("barras", rig, 12);
    }
}

TEST_CASE("ws154 coverage: Rack with a mini-panel open", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Rack);
        (void)rig.rack->runAction("panel:open");
        requireCoveredBoth("rack", rig, 30);
    }
}

TEST_CASE("ws154 coverage: Chain with a node selected", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Chain);
        REQUIRE(rig.rack->chainVisible());
        requireCoveredBoth("cadena", rig, 8);
        auto* chain = rig.rack->chainView();
        for (const auto& node : chain->state().nodes)
            if (node.kind == ChainNodeKind::Plugin)
            {
                chain->selectNode(node.id);
                requireCoveredBoth("cadena con un plugin seleccionado", rig, 10);
                break;
            }
        // Un envío del primer canal al segundo, para ver los botones del panel de un envío.
        const auto& channels = rig.engine->state().channels;
        (void)rig.engine->addBus("Bus de prueba", 2);
        ChannelId bus;
        for (const auto& c : channels)
            if (c.bus)
                bus = c.id;
        REQUIRE(bus.isValid());
        REQUIRE(rig.engine->addSend(channels[0].id, SendTarget::toBus(bus), false) == CommandResult::Ok);
        chain->setChannel(channels[0].id);
        // WS-163 (b): el envío ya no se selecciona (no hay panel de envío); sus controles son las filas de la columna
        // «Salida y envíos», que salen en la cobertura de la cadena (un envío creado, una fila a −∞ y las keys).
        REQUIRE(chain->state().sends.size() == 1);
        REQUIRE(chain->column().isVisible());
        REQUIRE(chain->column().rowFor(bus) != nullptr);
        CHECK(chain->column().rowFor(bus)->data().exists());
        requireCoveredBoth("cadena con la columna y un envio en una fila", rig, 12);
        chain->selectNode(makeNodeId(NodeSpace::ChannelPre, channels[0].id.value));
        requireCoveredBoth("cadena con el fin de canal seleccionado", rig, 12);
        chain->selectEdge(0);
        requireCoveredBoth("cadena con un cable seleccionado", rig, 10);
    }
}

TEST_CASE("ws154 coverage: Cues", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Cues);
        REQUIRE(rig.rack->snapshotsVisible());
        requireCoveredBoth("cues", rig, 14);
    }
}

TEST_CASE("ws154 coverage: Channels and Device", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Channels);
        REQUIRE(rig.rack->channelsVisible());
        requireCoveredBoth("canales", rig, 20);
        rig.rack->channelsView()->setTab(ChannelsTab::Device);
        requireCoveredBoth("dispositivo", rig, 8);
    }
}

TEST_CASE("ws154 coverage: Mapping", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Mapping);
        REQUIRE(rig.rack->mappingVisible());
        requireCoveredBoth("mapping", rig, 8);
    }
}

TEST_CASE("ws154 coverage: plugin screen and library", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        PluginId first;
        for (const auto& c : rig.engine->state().channels)
            if (!c.slots.empty())
            {
                first = c.slots.front().id;
                break;
            }
        REQUIRE(first.isValid());
        rig.rack->showPluginScreen(true, first);
        REQUIRE(rig.rack->pluginScreenVisible());
        requireCoveredBoth("pantalla de plugin", rig, 8);
        rig.rack->showPluginScreen(false);
        rig.rack->showPlugins(true);
        REQUIRE(rig.rack->pluginsVisible());
        requireCoveredBoth("biblioteca", rig, 8);
    }
}

TEST_CASE(
    "ws154 bubble: outside the help mode a still mouse shows nothing; in the mode it shows at once, as a component",
    "[ws154][bubble][ws194]")
{
    JuceFixture fx;
    Rig rig;
    auto& layer = rig.rack->helpLayer();
    auto& mute = rig.rack->column(0)->muteToggle();
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    REQUIRE(!layer.isVisible());
    REQUIRE(!layer.bubbleVisible());
    const auto centre = rig.rack->getLocalArea(mute.getParentComponent(), mute.getBounds()).getCentre();

    // Fuera del modo (WS-194): el ratón llega al control, se mueve y se queda quieto más que el antiguo retardo
    // (600 ms): no sale burbuja y la capa sigue oculta.
    mute.mouseEnter(mouseAt(mute, mute.getLocalBounds().getCentre(), false));
    mute.mouseMove(mouseAt(mute, mute.getLocalBounds().getCentre(), false));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(700);
    CHECK(!layer.bubbleVisible());
    CHECK(!layer.isVisible());
    CHECK(!layer.hitTest(centre.x, centre.y));
    // Nada escucha el ratón del Rack por la capa: no es un Timer (sin espera de hover), y fuera del modo no
    // intercepta clics ni en ella ni en sus hijos. (JUCE no deja despachar un evento por la raíz sin una ventana real,
    // así que esto y `hitTest` son lo que protege contra un hover reintroducido por listener.)
    static_assert(!std::is_base_of_v<juce::Timer, HelpLayer>);
    bool onThis = true;
    bool onChildren = true;
    layer.getInterceptsMouseClicks(onThis, onChildren);
    CHECK(!onThis);
    CHECK(!onChildren);

    // En el modo ayuda, pasar el ratón sobre el control enseña su frase al instante.
    rig.rack->setHelpMode(true);
    REQUIRE(layer.mode());
    layer.mouseMove(mouseAt(layer, centre, false));
    REQUIRE(layer.bubbleVisible());
    CHECK(layer.bubbleText() == help::textFor(&mute));
    CHECK(layer.bubbleText().isNotEmpty());
    CHECK(layer.isVisible());
    CHECK(layer.getParentComponent() == rig.rack.get()); // hija de la vista, no ventana propia
    CHECK(!layer.isOnDesktop());
    CHECK(rig.rack->getLocalBounds().contains(layer.bubbleBounds()));
    CHECK(!layer.bubbleBounds().intersects(rig.rack->getLocalArea(mute.getParentComponent(), mute.getBounds())));
    CHECK(juce::Desktop::getInstance().getNumComponents() == desktopBefore);

    // Al salir del modo la burbuja se va con él.
    rig.rack->setHelpMode(false);
    CHECK(!layer.bubbleVisible());
    CHECK(!layer.isVisible());
    CHECK(juce::Desktop::getInstance().getNumComponents() == desktopBefore);

    // Un componente sin ayuda no enseña nada.
    layer.showFor(rig.rack.get());
    CHECK(!layer.bubbleVisible());
}

TEST_CASE("ws154 bubble: the help of a control of every mode finds its text", "[ws154][bubble]")
{
    JuceFixture fx;
    Rig rig;
    for (const auto mode : {Mode::Rack, Mode::Chain, Mode::Cues, Mode::Channels, Mode::Mapping})
    {
        rig.rack->showMode(mode);
        auto& layer = rig.rack->helpLayer();
        // El botón del modo activo de la franja siempre existe y lleva su ayuda.
        auto& button = rig.rack->modeBar().modeButton(mode);
        layer.showFor(&button);
        INFO(modeLabel(mode));
        CHECK(layer.bubbleVisible());
        CHECK(layer.bubbleText().contains(juce::String::fromUTF8(modeLabel(mode))));
        layer.hide();
    }
}

TEST_CASE("ws154 bubble: stays clear of the docked editor gap", "[ws154][bubble]")
{
    JuceFixture fx;
    Rig rig;
    auto& layer = rig.rack->helpLayer();
    auto& button = rig.rack->modeBar().modeButton(Mode::Chain);
    const auto anchor = rig.rack->getLocalArea(button.getParentComponent(), button.getBounds());
    // Un hueco de editor que ocupa justo lo que hay debajo del botón: la burbuja no puede ir ahí.
    const juce::Rectangle<int> gap(0, anchor.getBottom(), rig.rack->getWidth(),
                                   rig.rack->getHeight() - anchor.getBottom());
    layer.setEditorGapProvider([gap]() -> std::optional<juce::Rectangle<int>> { return gap; });
    layer.showFor(&button);
    REQUIRE(layer.bubbleVisible());
    CHECK(!layer.bubbleBounds().intersects(gap));
    CHECK(!layer.bubbleBounds().intersects(anchor));
    CHECK(rig.rack->getLocalBounds().contains(layer.bubbleBounds()));
    layer.setEditorGapProvider({});
}

TEST_CASE("ws154 help mode: a touch shows the help and does not run the control", "[ws154][mode]")
{
    JuceFixture fx;
    Rig rig(Density::Touch);
    rig.rack->showMode(Mode::Rack);
    auto& layer = rig.rack->helpLayer();
    auto& helpButton = rig.rack->modeBar().helpButton();
    auto& mute = rig.rack->column(0)->muteToggle();
    const bool muteBefore = rig.engine->state().channels.at(0).mute;
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    // «?» entra en el modo ayuda.
    REQUIRE(helpButton.onClick);
    helpButton.onClick();
    REQUIRE(rig.rack->helpMode());
    CHECK(helpButton.isToggled());
    CHECK(layer.isVisible());
    CHECK(layer.getBounds() == rig.rack->getLocalBounds()); // cubre toda la ventana, sin ser una ventana
    CHECK(!layer.isOnDesktop());

    // Tocar el mute enseña su ayuda al instante y NO lo ejecuta.
    const auto centre = rig.rack->getLocalArea(mute.getParentComponent(), mute.getBounds()).getCentre();
    REQUIRE(layer.hitTest(centre.x, centre.y)); // la capa se queda con el toque
    layer.mouseDown(mouseAt(layer, centre));
    layer.mouseUp(mouseAt(layer, centre, false));
    REQUIRE(layer.bubbleVisible());
    CHECK(layer.bubbleText() == help::textFor(&mute));
    CHECK(rig.engine->state().channels.at(0).mute == muteBefore);
    CHECK(!mute.isActive());

    // Tocar otro control cambia la burbuja.
    auto& solo = rig.rack->column(0)->soloToggle();
    const auto soloCentre = rig.rack->getLocalArea(solo.getParentComponent(), solo.getBounds()).getCentre();
    layer.mouseDown(mouseAt(layer, soloCentre));
    CHECK(layer.bubbleText() == help::textFor(&solo));
    CHECK(layer.bubbleText() != help::textFor(&mute));

    // Otro toque en «?» sale del modo y quita la capa.
    const auto helpCentre = rig.rack->getLocalArea(helpButton.getParentComponent(), helpButton.getBounds()).getCentre();
    layer.mouseDown(mouseAt(layer, helpCentre));
    CHECK(!rig.rack->helpMode());
    CHECK(!helpButton.isToggled());
    CHECK(!layer.isVisible());
    CHECK(!layer.bubbleVisible());
    CHECK(juce::Desktop::getInstance().getNumComponents() == desktopBefore);

    // Fuera del modo, el toque llega al control y lo ejecuta (la capa no estorba).
    CHECK(!layer.hitTest(centre.x, centre.y));
}

TEST_CASE("ws154 help mode: Escape leaves it and the key does nothing else", "[ws154][mode]")
{
    JuceFixture fx;
    Rig rig;
    rig.rack->setHelpMode(true);
    REQUIRE(rig.rack->helpMode());
    CHECK(rig.rack->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK(!rig.rack->helpMode());
    CHECK(!rig.rack->helpLayer().isVisible());
    // Sin modo ayuda, Esc no se consume aquí.
    CHECK(!rig.rack->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
}

TEST_CASE("ws154 help mode: tapping the help button when off turns it on, and it explains itself", "[ws154][mode]")
{
    JuceFixture fx;
    Rig rig;
    auto& helpButton = rig.rack->modeBar().helpButton();
    CHECK(help::textFor(&helpButton).contains("Esc"));
    CHECK(!rig.rack->helpMode());
    helpButton.onClick();
    CHECK(rig.rack->helpMode());
    // En modo ayuda se puede consultar el propio «?» sin salir? No: el segundo toque sale (criterio de la tarea).
    rig.rack->setHelpMode(false);
    CHECK(!helpButton.isToggled());
}

TEST_CASE("ws154 mode bar: the help button fits and keeps the plan free of overlaps", "[ws154][layout]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
        for (const int width : {1366, 1024, 800})
        {
            Rig rig(d, width, 768);
            auto& bar = rig.rack->modeBar();
            const auto parts = bar.visibleParts();
            for (std::size_t i = 0; i < parts.size(); ++i)
            {
                CHECK(bar.getLocalBounds().contains(parts[i]));
                for (std::size_t j = i + 1; j < parts.size(); ++j)
                    CHECK(!parts[i].intersects(parts[j]));
            }
            const auto helpBounds = bar.helpButton().getBounds();
            const auto ctl = layoutFor(d, currentTextScale()).ctl;
            CHECK(helpBounds.getWidth() >= ctl);
            CHECK(helpBounds.getHeight() >= ctl);
        }
}

TEST_CASE("ws154 coverage: the walker flags a control without help and accepts one with it", "[ws154][coverage]")
{
    JuceFixture fx;
    Rig rig;
    rig.rack->showMode(Mode::Rack);
    const auto before = measure(*rig.rack);
    CHECK(before.missing.empty());

    WsButton stray("Suelto");
    stray.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    rig.rack->addAndMakeVisible(stray);
    stray.setBounds(300, 300, 120, 44);
    const auto flagged = measure(*rig.rack);
    CHECK(flagged.controls == before.controls + 1);
    REQUIRE(flagged.missing.size() == 1);
    CHECK(flagged.missing.front().find("WsButton") != std::string::npos);

    help::set(stray, "cues.save");
    const auto fixed = measure(*rig.rack);
    CHECK(fixed.missing.empty());
    CHECK(fixed.withHelp == before.withHelp + 1);

    // Un id que no está en la tabla cuenta como error aunque el componente lo lleve.
    help::set(stray, "no.existe");
    CHECK(measure(*rig.rack).missing.size() == 1);
    rig.rack->removeChildComponent(&stray);
}

TEST_CASE("ws154 coverage: Cues with a cue selected and the triggers open", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Cues);
        auto* cues = rig.rack->snapshotsView();
        REQUIRE(cues != nullptr);
        cues->select(0);
        cues->setTriggersOpen(true);
        requireCoveredBoth("cues con un cue seleccionado y disparadores", rig, 20);
    }
}

TEST_CASE("ws154 coverage: Mapping with the add and range panels", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Mapping);
        auto* mapping = rig.rack->mappingView();
        REQUIRE(mapping != nullptr);
        mapping->openAdd();
        requireCoveredBoth("mapping, anadir asignacion", rig, 8);
        mapping->closeAdd();
        MappingRow row; // una fila de parámetro ya asignada: la única que ofrece el editor de rango
        row.hasOptions = true;
        row.assigned = true;
        mapping->openRange(row);
        REQUIRE(mapping->rangeOpen());
        requireCoveredBoth("mapping, rango", rig, 8);
    }
}

TEST_CASE("ws154 coverage: Channels with the rename panel, the Rack channel menu and the library templates",
          "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Channels);
        rig.rack->channelsView()->openRename();
        requireCoveredBoth("canales, renombrar", rig, 8);
        rig.rack->channelsView()->entryPanel().close();

        rig.rack->showMode(Mode::Rack);
        rig.rack->openChannelMenu(rig.engine->state().channels.front().id);
        REQUIRE(rig.rack->channelMenuOpen());
        requireCoveredBoth("rack, menu del canal", rig, 8);
        rig.rack->closeChannelMenu();

        rig.rack->showPlugins(true);
        rig.rack->pluginsView()->showTab(PluginLibraryView::Tab::Templates);
        requireCoveredBoth("biblioteca, plantillas", rig, 5);
        rig.rack->pluginsView()->showTab(PluginLibraryView::Tab::Failed);
        requireCoveredBoth("biblioteca, fallidos", rig, 5);
    }
}

TEST_CASE("ws154 coverage: plugin screen with the parameters sheet and with SHOW", "[ws154][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        PluginId first;
        for (const auto& c : rig.engine->state().channels)
            if (!c.slots.empty())
            {
                first = c.slots.front().id;
                break;
            }
        REQUIRE(first.isValid());
        rig.rack->showPluginScreen(true, first);
        rig.rack->pluginScreen()->openParamsSheet();
        requireCoveredBoth("pantalla de plugin con hoja de parametros", rig, 12);
    }
}

TEST_CASE("ws154 help mode: PANIC stays reachable by touch, arms, turns on and off, and is never covered",
          "[ws154][mode][panic]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.rack->showMode(Mode::Rack);
        auto& layer = rig.rack->helpLayer();
        auto& panic = rig.rack->topBar().panicButton();
        const auto centre = rig.rack->getLocalArea(panic.getParentComponent(), panic.getBounds()).getCentre();
        const auto showCentre =
            rig.rack->getLocalArea(panic.getParentComponent(), rig.rack->topBar().showSwitch().getBounds()).getCentre();

        // Activar: en modo ayuda la capa no cubre PANICO (el toque llega al botón) y sí cubre el resto de la barra.
        rig.rack->setHelpMode(true);
        REQUIRE(rig.rack->helpMode());
        CHECK_FALSE(layer.hitTest(centre.x, centre.y));
        CHECK(layer.hitTest(showCentre.x, showCentre.y));
        panic.pressAt(5000);
        panic.releaseAt(5040);
        CHECK(rig.engine->state().panic.on);
        CHECK_FALSE(rig.rack->helpMode()); // activar el pánico saca del modo ayuda
        CHECK_FALSE(layer.isVisible());
        CHECK_FALSE(layer.bubbleVisible());

        // Desactivar: manteniendo pulsado 1 s, también dentro del modo ayuda (sin burbuja sobre el botón).
        rig.engine->update(0.1);
        rig.rack->setHelpMode(true);
        CHECK_FALSE(layer.hitTest(centre.x, centre.y));
        panic.pressAt(20000);
        panic.tickAt(20500);
        CHECK(rig.engine->state().panic.on); // a medias: todavía no
        panic.tickAt(21000);
        CHECK_FALSE(rig.engine->state().panic.on);
        panic.releaseAt(21010);
        CHECK(rig.rack->helpMode()); // apagarlo no saca del modo
        CHECK_FALSE(layer.bubbleVisible());
        rig.rack->setHelpMode(false);
    }
}

// =====================================================================================================================
// WS-160: ayuda en las capas de la ventana principal (AppShell) y despacho real del toque a PANICO en modo ayuda.
// Todo sobre MockEngine y AppShell sin ventana (nunca en el escritorio): los diálogos nativos y «Abrir carpeta» se
// sustituyen por funciones inyectadas y las pulsaciones llaman a los manejadores de JUCE, sin entrada del sistema.
// =====================================================================================================================
namespace
{
struct ShellRig
{
    explicit ShellRig(Density d = Density::Normal, int width = 1366, int height = 900)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        engine->setDiagnosticsFolder("C:/Prueba/BacklineDSP/diagnostics");
        AppShellOptions o;
        o.density = d;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->rack().setPluginLibrary(&library, tmp.path / "datos");
        shell->setTextFocusProbe([] { return false; });
        SettingsInfo info;
        info.dataDir = "C:/Prueba/BacklineDSP";
        info.noticesPath = "C:/Prueba/BacklineDSP/THIRD_PARTY_NOTICES.md";
        shell->setSettingsInfo(info);
        shell->onOpenFolder = [this](const std::string&) { ++openedFolders; }; // nunca abre el explorador
        shell->onChooseSavePath = [](const std::string&, std::function<void(const std::string&)>) {};
        shell->onOpenNotices = [this] { ++openedNotices; };
        shell->setVisible(true); // sin ventana: sólo la marca, para que getComponentAt recorra el árbol
        shell->refresh(now);
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    void setShow(bool on)
    {
        const auto result = engine->setShowMode(on);
        REQUIRE((result == CommandResult::Ok || result == CommandResult::NoChange)); // ya estaba así: sin cambio
        engine->update(0.1);
        tick();
    }
    juce::Point<int> centreOf(juce::Component& c) const
    {
        return shell->getLocalArea(c.getParentComponent(), c.getBounds()).getCentre();
    }
    ws087::TempDir tmp;
    std::unique_ptr<MockEngine> engine;
    ws087::StubLibrary library;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
    int openedFolders = 0;
    int openedNotices = 0;
};

/// Controles visibles bajo `layer` (una capa de la ventana) que cuenta el recorrido.
Coverage measureUnder(AppShell& shell, juce::Component& layer)
{
    Coverage out;
    walk(shell, layer, out);
    return out;
}

/// Una pulsación con el dedo: baja y sube sobre `point` (coordenadas de la capa de ayuda), sin movimiento previo.
void tap(HelpLayer& layer, juce::Point<int> point)
{
    layer.mouseDown(mouseAt(layer, point));
    layer.mouseUp(mouseAt(layer, point, false));
}

/// Datos para que Ajustes › Plugins tenga todas sus filas: una carpeta, una colección con un plugin y una plantilla.
void seedSettingsData(ShellRig& rig)
{
    auto* prefs = rig.shell->rack().libraryPrefs();
    REQUIRE(prefs != nullptr);
    CHECK(prefs->addScanFolder(rig.tmp.folder("mis-plugins")) == AddFolderResult::Added);
    std::string voz;
    REQUIRE(prefs->createCollection("Voz", &voz) == CollectionResult::Ok);
    CHECK(prefs->addToCollection(voz, PluginKey{PluginFormatId::Vst3, "u1"}, "EQ uno") == CollectionResult::Ok);
    const auto channel = rig.engine->state().channels.front().id;
    REQUIRE(rig.shell->rack().runAction("tplopen:ch" + juce::String(static_cast<int>(channel.value))) == "ok");
    REQUIRE(rig.shell->rack().templateEntryPanel() != nullptr);
    rig.shell->rack().templateEntryPanel()->setName("Voz base");
    rig.shell->rack().templateEntryPanel()->setDescription("");
    REQUIRE(rig.shell->rack().templateEntryPanel()->submit());
}

CloseView allChoicesView()
{
    CloseView v;
    v.confirm = true;
    v.title = "Cerrar";
    v.detail = "Detalle";
    v.choices = {{CloseAction::SaveAndQuit, "Guardar y salir"},
                 {CloseAction::DiscardAndQuit, "Salir sin guardar"},
                 {CloseAction::Quit, "Salir"},
                 {CloseAction::Cancel, "Cancelar"}};
    return v;
}

ShellInputs lostLink(bool hasState)
{
    ShellInputs in;
    in.connection = ConnectionStatus::Lost;
    in.hasState = hasState;
    return in;
}

juce::KeyPress panicKey()
{
    return keyPressFromChord(KeyChord{Key::Space, true, false, false}); // Ctrl+Espacio (Cmd+Espacio en macOS)
}
} // namespace

TEST_CASE("ws160 help: the new texts are in the table and say when SHOW blocks the control", "[ws160][help]")
{
    for (const char* id :
         {"settings.close", "settings.midi-device", "settings.density-touch", "settings.theme-light",
          "settings.folder-scan", "settings.diag-export", "palette.search", "palette.rows", "pairing.toggle",
          "pairing.token", "close.save", "close.cancel", "shell.retry", "shell.report-folder"})
        CHECK(help::find(id) != nullptr);
    // Lo que SHOW bloquea de verdad (ShowModePolicy::ChangeAppearance) lo dice la frase; el informe y buscar MIDI no.
    for (const char* id :
         {"settings.density-touch", "settings.theme-light", "settings.thumbs-yes", "settings.folder-add",
          "settings.collection-remove", "settings.template-import", "settings.midi-device"})
        CHECK(std::string(help::find(id)->text).find("SHOW") != std::string::npos);
    CHECK(std::string(help::find("settings.diag-export")->text).find("también con SHOW") != std::string::npos);
    CHECK(std::string(help::find("settings.midi-refresh")->text).find("también con SHOW") != std::string::npos);
}

TEST_CASE("ws160 coverage: Settings, every section, in Normal and Touch, with and without SHOW", "[ws160][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d, 1400, 4200); // alta: todo el contenido a la vista, sin desplazar
        seedSettingsData(rig);
        for (const bool show : {false, true})
        {
            rig.setShow(show);
            const std::string suffix =
                std::string(d == Density::Touch ? " tactil" : " normal") + (show ? " con SHOW" : "");
            struct Case
            {
                SettingsSection section;
                const char* name;
                int minControls;
            };
            for (const auto& c :
                 {Case{SettingsSection::Midi, "ajustes MIDI", 8}, Case{SettingsSection::Tablet, "ajustes Tablet", 7},
                  Case{SettingsSection::Appearance, "ajustes Apariencia", 22},
                  Case{SettingsSection::Plugins, "ajustes Plugins", 15},
                  Case{SettingsSection::Data, "ajustes Datos", 10}})
            {
                rig.shell->openSettings(c.section);
                rig.tick();
                REQUIRE(rig.shell->settingsVisible());
                requireCoverage((std::string(c.name) + suffix).c_str(), measureUnder(*rig.shell, rig.shell->settings()),
                                c.minControls);
            }
            if (!show)
            {
                // El panel de nombre de Ajustes (renombrar una colección) lleva su ayuda.
                rig.shell->openSettings(SettingsSection::Plugins);
                rig.tick();
                auto* rename = rig.shell->settings().renameCollectionButton(0);
                REQUIRE(rename != nullptr);
                rename->onClick();
                REQUIRE(rig.shell->settings().entryPanel().isVisible());
                requireCoverage(("ajustes, panel de nombre" + suffix).c_str(),
                                measureUnder(*rig.shell, rig.shell->settings()), 18);
                rig.shell->settings().entryPanel().close();
            }
            rig.shell->closeSettings();
        }
    }
}

TEST_CASE("ws160 coverage: command palette", "[ws160][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        for (const bool show : {false, true})
        {
            rig.setShow(show);
            rig.shell->openPalette();
            REQUIRE(rig.shell->paletteVisible());
            requireCoverage(show ? "paleta con SHOW" : "paleta", measureUnder(*rig.shell, rig.shell->palette()), 1);
            // La lista de filas (dentro de un Viewport) es un solo componente que recibe el toque: lleva su ayuda.
            juce::Viewport* list = nullptr;
            for (auto* child : rig.shell->palette().getChildren())
                if (auto* v = dynamic_cast<juce::Viewport*>(child))
                    list = v;
            REQUIRE(list != nullptr);
            REQUIRE(list->getViewedComponent() != nullptr);
            CHECK(help::idOf(*list->getViewedComponent()) == "palette.rows");
            CHECK(help::idOf(rig.shell->palette().searchBox()) == "palette.search");
            rig.shell->closePalette();
        }
    }
}

TEST_CASE("ws160 coverage: pairing panel", "[ws160][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        for (const bool show : {false, true})
        {
            rig.setShow(show);
            rig.shell->openPairing();
            REQUIRE(rig.shell->pairingVisible());
            // Con dos direcciones y token hay todos los botones: cerrar, interruptor, token y una por dirección.
            auto view = rig.shell->pairing().view();
            view.addresses = {"192.168.1.20", "10.0.0.7"};
            view.selected = 0;
            view.url = "http://192.168.1.20:9470/";
            view.tokenButtonLabel = "Mostrar token";
            view.toggleEnabled = true;
            rig.shell->pairing().setView(view);
            REQUIRE(rig.shell->pairing().addressButton(1) != nullptr);
            requireCoverage(show ? "emparejado con SHOW" : "emparejado", measureUnder(*rig.shell, rig.shell->pairing()),
                            5);
            rig.shell->closePairing();
        }
    }
}

TEST_CASE("ws160 coverage: close dialog, whatever the choices", "[ws160][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        for (const bool show : {false, true})
        {
            rig.setShow(show);
            rig.shell->showCloseView(allChoicesView());
            REQUIRE(rig.shell->closePanelVisible());
            REQUIRE(rig.shell->closeButton(3) != nullptr);
            auto* panel = rig.shell->closeButton(0)->getParentComponent();
            requireCoverage(show ? "cierre con SHOW" : "cierre", measureUnder(*rig.shell, *panel), 4);
            CHECK(help::idOf(*rig.shell->closeButton(0)) == "close.save");
            CHECK(help::idOf(*rig.shell->closeButton(1)) == "close.discard");
            CHECK(help::idOf(*rig.shell->closeButton(2)) == "close.quit");
            CHECK(help::idOf(*rig.shell->closeButton(3)) == "close.cancel");
            // «Reintentar» (guardar falló) es la misma acción que «Guardar y salir»: lleva su ayuda.
            rig.shell->showSaveFailure("No se pudo");
            REQUIRE(rig.shell->closeButton(2) != nullptr);
            requireCoverage("cierre tras un fallo de guardado", measureUnder(*rig.shell, *panel), 3);
            CHECK(help::idOf(*rig.shell->closeButton(0)) == "close.save");
            rig.shell->hideClosePanel();
        }
    }
}

TEST_CASE("ws160 coverage: connection strip, panel and the diagnostics entry of the alerts list", "[ws160][coverage]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        {
            // Motor perdido con estado: franja con «Relanzar motor» sobre el Rack, que sigue a la vista.
            ShellRig rig(d);
            rig.shell->setInputsProvider([] { return lostLink(true); });
            rig.tick();
            REQUIRE(rig.shell->bannerVisible());
            REQUIRE(rig.shell->actionVisible());
            CHECK(help::idOf(rig.shell->actionButton()) == "shell.retry");
            requireCoverage("franja de conexion + Rack", measureUnder(*rig.shell, *rig.shell), 12);
        }
        {
            // Sin estado: panel central con «Reintentar» (el Rack no se ve).
            ShellRig rig(d);
            rig.shell->setInputsProvider([] { return lostLink(false); });
            rig.tick();
            REQUIRE(rig.shell->panelVisible());
            REQUIRE(rig.shell->actionVisible());
            requireCoverage("panel de conexion", measureUnder(*rig.shell, *rig.shell), 1);
            CHECK(help::textFor(&rig.shell->actionButton()).isNotEmpty());
        }
        {
            // WS-253 (a): el informe guardado es una entrada de la lista de avisos con «Abrir carpeta» (nunca se abre:
            // la acción está inyectada). La lista se abre al pedir su botón, como haría un toque en el indicador.
            ShellRig rig(d, 1366, 1400);
            rig.shell->openSettings(SettingsSection::Data);
            rig.tick();
            auto* exportButton = rig.shell->settings().exportButton();
            REQUIRE(exportButton != nullptr);
            exportButton->onClick();
            rig.tick();
            auto* openFolder = alertsprobe::AlertsProbe(*rig.shell).actionOf("diagnostics.saved");
            REQUIRE(openFolder != nullptr);
            REQUIRE(rig.shell->alertListOpen());
            CHECK(help::idOf(*openFolder) == "shell.report-folder");
            requireCoverage("lista de avisos con Abrir carpeta", measureUnder(*rig.shell, *rig.shell), 12);
            CHECK(rig.openedFolders == 0);
        }
    }
}

TEST_CASE("ws160 coverage: the walker also flags a control without help inside a layer", "[ws160][coverage]")
{
    JuceFixture fx;
    ShellRig rig;
    rig.shell->openPairing();
    REQUIRE(rig.shell->pairingVisible());
    const auto before = measureUnder(*rig.shell, rig.shell->pairing());
    CHECK(before.missing.empty());
    WsButton stray("Suelto");
    stray.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    rig.shell->pairing().addAndMakeVisible(stray);
    stray.setBounds(5, 5, 100, 44);
    const auto flagged = measureUnder(*rig.shell, rig.shell->pairing());
    CHECK(flagged.missing.size() == 1);
    rig.shell->pairing().removeChildComponent(&stray);
}

TEST_CASE("ws160 help mode: Settings, palette, pairing, close dialog and connection strip swallow the touch",
          "[ws160][mode]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d, 1366, 1000);
        auto& shell = *rig.shell;
        auto& layer = shell.helpLayer();
        const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
        auto& helpButton = shell.rack().modeBar().helpButton();

        // ---- Ajustes: «Cerrar» enseña su ayuda y no se ejecuta
        shell.openSettings(SettingsSection::Midi);
        rig.tick();
        shell.rack().setHelpMode(true);
        REQUIRE(layer.mode());
        CHECK(layer.isVisible());
        CHECK_FALSE(layer.isOnDesktop());
        auto& closeButton = shell.settings().closeButton();
        const auto closeCentre = rig.centreOf(closeButton);
        CHECK(shell.getComponentAt(closeCentre) == &layer);
        tap(layer, closeCentre);
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleOwner() == &closeButton);
        CHECK(layer.bubbleText() == help::textFor(&closeButton));
        CHECK(layer.bubbleText().contains("Cierra Ajustes"));
        CHECK(shell.settingsVisible()); // el toque no cerró Ajustes
        // Un botón del contenido (un dispositivo MIDI) también: «Buscar dispositivos» no se ejecuta.
        auto* refresh = shell.settings().refreshDevicesButton();
        REQUIRE(refresh != nullptr);
        const auto refreshCentre = shell.getLocalArea(refresh->getParentComponent(), refresh->getBounds()).getCentre();
        const auto scansBefore = rig.engine->state().control.midiDevice;
        tap(layer, refreshCentre);
        CHECK(layer.bubbleText() == help::textFor(refresh));
        CHECK(layer.bubbleText().contains("MIDI"));
        CHECK(rig.engine->state().control.midiDevice == scansBefore);
        // «?» sigue a la vista sobre Ajustes: otro toque en él sale del modo ayuda y Ajustes se queda.
        tap(layer, rig.centreOf(helpButton));
        CHECK_FALSE(shell.rack().helpMode());
        CHECK_FALSE(layer.mode());
        CHECK_FALSE(layer.isVisible());
        CHECK(shell.settingsVisible());
        shell.closeSettings();

        // ---- Paleta: el campo de búsqueda y una fila enseñan su ayuda; tocar fuera de la caja no cierra la paleta
        shell.openPalette();
        REQUIRE(shell.paletteVisible());
        shell.rack().setHelpMode(true);
        REQUIRE(layer.mode());
        auto& palette = shell.palette();
        const auto searchCentre = rig.centreOf(palette.searchBox());
        CHECK(shell.getComponentAt(searchCentre) == &layer);
        tap(layer, searchCentre);
        CHECK(layer.bubbleText() == help::textFor(&palette.searchBox()));
        CHECK(layer.bubbleText().contains("Intro"));
        REQUIRE_FALSE(palette.results().empty());
        const auto rowCentre = palette.rowBounds(0).getCentre();
        tap(layer, rowCentre);
        CHECK(layer.bubbleText().contains("toca uno para ejecutarlo"));
        CHECK(shell.paletteVisible()); // la fila no se ejecutó
        tap(layer, {2, 2});            // el velo, fuera de la caja: en el uso normal cerraría la paleta
        CHECK(shell.paletteVisible());
        CHECK_FALSE(layer.bubbleVisible());
        // «?» queda bajo el velo de la paleta, pero su sitio sigue sirviendo para salir del modo.
        tap(layer, rig.centreOf(helpButton));
        CHECK_FALSE(shell.rack().helpMode());
        CHECK(shell.paletteVisible());
        shell.closePalette();

        // ---- Emparejado: cerrar y el interruptor enseñan su ayuda, sin cerrar ni tocar la red
        int lanCalls = 0;
        shell.onSetLan = [&lanCalls](bool)
        {
            ++lanCalls;
            return CommandResult::Ok;
        };
        shell.openPairing();
        rig.tick();
        shell.rack().setHelpMode(true);
        tap(layer, rig.centreOf(shell.pairing().closeButton()));
        CHECK(layer.bubbleText() == help::textFor(&shell.pairing().closeButton()));
        CHECK(shell.pairingVisible());
        tap(layer, rig.centreOf(shell.pairing().toggleButton()));
        CHECK(layer.bubbleText().contains("red local"));
        CHECK(lanCalls == 0);
        shell.rack().setHelpMode(false);
        shell.closePairing();

        // ---- Diálogo de cierre: cada opción enseña su ayuda y ninguna se ejecuta
        std::vector<CloseAction> chosen;
        shell.onCloseAction = [&chosen](CloseAction a) { chosen.push_back(a); };
        shell.showCloseView(allChoicesView());
        shell.rack().setHelpMode(true);
        const char* ids[] = {"close.save", "close.discard", "close.quit", "close.cancel"};
        for (std::size_t i = 0; i < 4; ++i)
        {
            auto* button = shell.closeButton(i);
            REQUIRE(button != nullptr);
            tap(layer, rig.centreOf(*button));
            CHECK(layer.bubbleOwner() == button);
            CHECK(layer.bubbleText() == help::textFor(button));
            CHECK(help::idOf(*button) == ids[i]);
        }
        CHECK(chosen.empty());
        CHECK(shell.closePanelVisible());
        shell.rack().setHelpMode(false);
        shell.hideClosePanel();

        // ---- Franja de conexión: «Relanzar motor» enseña su ayuda y no relanza nada
        int retries = 0;
        shell.onRetry = [&retries] { ++retries; };
        shell.setInputsProvider([] { return lostLink(true); });
        rig.tick();
        REQUIRE(shell.actionVisible());
        shell.rack().setHelpMode(true);
        tap(layer, rig.centreOf(shell.actionButton()));
        CHECK(layer.bubbleText() == help::textFor(&shell.actionButton()));
        CHECK(layer.bubbleText().contains("motor"));
        CHECK(retries == 0);
        shell.rack().setHelpMode(false);
        CHECK(juce::Desktop::getInstance().getNumComponents() == desktopBefore); // ninguna ventana de escritorio
    }
}

TEST_CASE("ws160 help mode: the layer of the window serves the Rack and the Rack's own layer stays inert",
          "[ws160][mode]")
{
    JuceFixture fx;
    ShellRig rig;
    auto& shell = *rig.shell;
    auto& rackLayer = shell.rack().helpLayer();
    auto& layer = shell.helpLayer();
    auto& mute = shell.rack().column(0)->muteToggle();

    // La ayuda la enseña la capa de la ventana; la del Rack no enseña nada.
    rackLayer.showFor(&mute);
    CHECK_FALSE(rackLayer.bubbleVisible());
    layer.showFor(&mute);
    REQUIRE(layer.bubbleVisible());
    CHECK(layer.bubbleText() == help::textFor(&mute));
    CHECK(shell.getLocalBounds().contains(layer.bubbleBounds()));
    CHECK(layer.getParentComponent() == &shell);
    layer.hide();

    // Modo ayuda: el estado lo lleva el Rack (botón «?», Esc, PANICO), la capa de la ventana lo refleja y es la única
    // que se queda con el toque.
    const bool muteBefore = rig.engine->state().channels.at(0).mute;
    shell.rack().modeBar().helpButton().onClick();
    REQUIRE(shell.rack().helpMode());
    CHECK(layer.mode());
    CHECK(shell.rack().modeBar().helpButton().isToggled());
    CHECK_FALSE(rackLayer.isVisible());
    CHECK(layer.isVisible());
    CHECK(layer.getBounds() == shell.getLocalBounds());
    const auto muteCentre = rig.centreOf(mute);
    CHECK(shell.getComponentAt(muteCentre) == &layer);
    tap(layer, muteCentre);
    CHECK(layer.bubbleText() == help::textFor(&mute));
    CHECK(rig.engine->state().channels.at(0).mute == muteBefore);
    // Fuera del modo, el toque llega al control.
    shell.rack().setHelpMode(false);
    CHECK_FALSE(layer.isVisible());
    CHECK(shell.getComponentAt(muteCentre) == &mute);
}

TEST_CASE("ws160 help mode: Escape leaves it with any layer open, through the window and through the layers",
          "[ws160][mode]")
{
    JuceFixture fx;
    ShellRig rig;
    auto& shell = *rig.shell;
    const juce::KeyPress esc(juce::KeyPress::escapeKey);

    // Sin modo ayuda, el escucha de las capas no consume Esc (Esc cierra la capa como siempre).
    CHECK_FALSE(shell.helpEscapeListener().keyPressed(esc, nullptr));

    // Emparejado abierto: la ventana saca primero del modo ayuda; el segundo Esc cierra la capa.
    shell.openPairing();
    shell.rack().setHelpMode(true);
    CHECK(shell.keyPressed(esc));
    CHECK_FALSE(shell.rack().helpMode());
    CHECK(shell.pairingVisible());
    (void)shell.keyPressed(esc);
    CHECK_FALSE(shell.pairingVisible()); // la capa pierde su Esc sólo mientras haya modo ayuda

    // Las capas se quedan con el teclado cuando tienen el foco: JUCE consulta primero su KeyListener, que es el de la
    // ventana (registrado en Ajustes, paleta y su campo, emparejado y cierre), y éste saca del modo ayuda.
    shell.openSettings(SettingsSection::Midi);
    shell.rack().setHelpMode(true);
    CHECK(shell.helpEscapeListener().keyPressed(esc, &shell.settings()));
    CHECK_FALSE(shell.rack().helpMode());
    CHECK_FALSE(shell.helpLayer().isVisible());
    CHECK(shell.settingsVisible()); // Ajustes no se cerró con ese Esc
    shell.closeSettings();

    // Diálogo de cierre: Esc = Cancelar sólo cuando no hay modo ayuda.
    shell.showCloseView(allChoicesView());
    shell.rack().setHelpMode(true);
    CHECK(shell.keyPressed(esc));
    CHECK(shell.closePanelVisible());
    CHECK_FALSE(shell.rack().helpMode());
    CHECK(shell.keyPressed(esc));
    CHECK_FALSE(shell.closePanelVisible());
}

TEST_CASE("ws160 help mode: the touch reaches PANIC through the real JUCE dispatch (Rack), Normal and Touch, with and "
          "without SHOW",
          "[ws160][mode][panic]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
        for (const bool show : {false, true})
        {
            Rig rig(d);
            rig.rack->showMode(Mode::Rack);
            if (show)
            {
                REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
                rig.engine->update(0.1);
            }
            auto& layer = rig.rack->helpLayer();
            auto& panic = rig.rack->topBar().panicButton();
            auto& showSwitch = rig.rack->topBar().showSwitch();
            const auto at = [&](juce::Component& c)
            { return rig.rack->getLocalArea(c.getParentComponent(), c.getBounds()).getCentre(); };
            const auto panicCentre = at(panic);

            // Antes del modo ayuda: el toque llega a PANICO.
            CHECK(rig.rack->getComponentAt(panicCentre) == &panic);

            rig.rack->setHelpMode(true);
            REQUIRE(rig.rack->helpMode());
            REQUIRE(layer.isVisible());
            // El despacho real de JUCE: el componente que recibe el toque es PANICO; los demás los recibe la capa.
            CHECK(rig.rack->getComponentAt(panicCentre) == &panic);
            CHECK(rig.rack->getComponentAt(at(showSwitch)) == &layer);
            CHECK(rig.rack->getComponentAt(at(rig.rack->modeBar().helpButton())) == &layer);
            CHECK(rig.rack->getComponentAt(at(rig.rack->column(0)->muteToggle())) == &layer);

            // Se entrega el toque a quien lo recibe, como hace JUCE con un dedo: baja y sube sobre el botón.
            auto* target = rig.rack->getComponentAt(panicCentre);
            REQUIRE(target == &panic);
            const auto local = panic.getLocalPoint(rig.rack.get(), panicCentre);
            target->mouseDown(mouseAt(*target, local));
            target->mouseUp(mouseAt(*target, local, false));
            CHECK(rig.engine->state().panic.on);
            CHECK_FALSE(rig.rack->helpMode()); // activar el pánico saca del modo ayuda
            CHECK_FALSE(layer.isVisible());
            CHECK_FALSE(layer.bubbleVisible());
        }
}

TEST_CASE("ws160 help mode: the touch reaches PANIC through the real JUCE dispatch (window), Normal and Touch, with "
          "and without SHOW",
          "[ws160][mode][panic]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
        for (const bool show : {false, true})
        {
            ShellRig rig(d);
            auto& shell = *rig.shell;
            rig.setShow(show);
            auto& layer = shell.helpLayer();
            auto& panic = shell.rack().topBar().panicButton();
            const auto panicCentre = rig.centreOf(panic);
            CHECK(shell.getComponentAt(panicCentre) == &panic);

            shell.rack().setHelpMode(true);
            REQUIRE(layer.isVisible());
            CHECK(shell.getComponentAt(panicCentre) == &panic);
            CHECK(shell.getComponentAt(rig.centreOf(shell.rack().topBar().showSwitch())) == &layer);
            CHECK(shell.getComponentAt(rig.centreOf(shell.rack().modeBar().helpButton())) == &layer);

            // También con una capa de la ventana abierta (Ajustes deja la barra superior a la vista).
            shell.openSettings(SettingsSection::Midi);
            rig.tick();
            REQUIRE(shell.settingsVisible());
            CHECK(shell.getComponentAt(panicCentre) == &panic);

            auto* target = shell.getComponentAt(panicCentre);
            REQUIRE(target == &panic);
            const auto local = panic.getLocalPoint(&shell, panicCentre);
            target->mouseDown(mouseAt(*target, local));
            target->mouseUp(mouseAt(*target, local, false));
            CHECK(rig.engine->state().panic.on);
            CHECK_FALSE(shell.rack().helpMode());
            CHECK_FALSE(layer.isVisible());
            shell.closeSettings();
        }
}

TEST_CASE("ws160 help mode: the PANIC shortcut leaves it and fires the panic; turning it off does not",
          "[ws160][mode][panic]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
        for (const bool show : {false, true})
        {
            ShellRig rig(d);
            auto& shell = *rig.shell;
            rig.setShow(show);
            shell.rack().setHelpMode(true);
            REQUIRE(shell.rack().helpMode());
            REQUIRE_FALSE(rig.engine->state().panic.on);

            CHECK(shell.keyPressed(panicKey()));
            CHECK(rig.engine->state().panic.on);
            CHECK_FALSE(shell.rack().helpMode()); // activar el pánico por atajo saca del modo ayuda
            CHECK_FALSE(shell.helpLayer().isVisible());
            CHECK_FALSE(shell.helpLayer().mode());
            CHECK_FALSE(shell.rack().modeBar().helpButton().isToggled());
            rig.engine->update(0.1);
            rig.tick();

            // Apagar por atajo exige repetir la pulsación y, como con el botón, no saca del modo ayuda.
            shell.rack().setHelpMode(true);
            CHECK(shell.keyPressed(panicKey())); // arma
            CHECK(rig.engine->state().panic.on);
            CHECK(shell.rack().helpMode());
            CHECK(shell.keyPressed(panicKey())); // confirma
            CHECK_FALSE(rig.engine->state().panic.on);
            CHECK(shell.rack().helpMode());
            shell.rack().setHelpMode(false);
        }
}

TEST_CASE("ws160 help mode: the palette command Panic on also leaves it", "[ws160][mode][panic]")
{
    JuceFixture fx;
    ShellRig rig;
    auto& shell = *rig.shell;
    shell.openPalette();
    shell.palette().setQuery("panico");
    int index = -1;
    for (std::size_t i = 0; i < shell.palette().results().size(); ++i)
        if (shell.palette().results()[i].action == PaletteAction::PanicOn)
            index = static_cast<int>(i);
    REQUIRE(index >= 0);
    shell.rack().setHelpMode(true);
    REQUIRE(shell.palette().activate(index));
    CHECK(rig.engine->state().panic.on);
    CHECK_FALSE(shell.rack().helpMode());
}

TEST_CASE("ws160 help mode: SHOW behaves the same with mouse and with touch (shows its help, never toggles)",
          "[ws160][mode][show]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
        for (const bool windowShell : {false, true})
        {
            ShellRig shellRig(d);
            Rig rackRig(d);
            RackView& rack = windowShell ? shellRig.shell->rack() : *rackRig.rack;
            MockEngine& engine = windowShell ? *shellRig.engine : *rackRig.engine;
            HelpLayer& layer = windowShell ? shellRig.shell->helpLayer() : rackRig.rack->helpLayer();
            juce::Component& root = windowShell ? static_cast<juce::Component&>(*shellRig.shell)
                                                : static_cast<juce::Component&>(*rackRig.rack);
            auto& showSwitch = rack.topBar().showSwitch();
            const auto centre = root.getLocalArea(showSwitch.getParentComponent(), showSwitch.getBounds()).getCentre();
            rack.setHelpMode(true);
            REQUIRE(layer.mode());

            for (const bool showOn : {false, true})
            {
                const auto result = engine.setShowMode(showOn);
                REQUIRE((result == CommandResult::Ok || result == CommandResult::NoChange));
                engine.update(0.1);
                if (windowShell)
                    shellRig.tick();
                layer.hide();
                INFO(std::string(windowShell ? "ventana" : "rack") << (showOn ? " con SHOW" : " sin SHOW"));

                // La capa se queda con el toque en SHOW (no pasa a través, a diferencia de PANICO).
                CHECK(root.getComponentAt(centre) == &layer);

                // Dedo: baja y sube sin movimiento previo.
                tap(layer, centre);
                REQUIRE(layer.bubbleVisible());
                CHECK(layer.bubbleOwner() == &showSwitch);
                CHECK(layer.bubbleText() == help::textFor(&showSwitch));
                CHECK(layer.bubbleText().contains("Modo SHOW"));
                CHECK(engine.state().showMode == showOn); // el toque no lo activó ni lo desactivó
                const auto fingerBounds = layer.bubbleBounds();

                // Ratón: pasar por encima y pulsar dan exactamente la misma ayuda.
                layer.hide();
                layer.mouseMove(mouseAt(layer, centre, false));
                REQUIRE(layer.bubbleVisible());
                CHECK(layer.bubbleOwner() == &showSwitch);
                CHECK(layer.bubbleBounds() == fingerBounds);
                layer.hide();
                layer.mouseDown(mouseAt(layer, centre));
                CHECK(layer.bubbleOwner() == &showSwitch);
                layer.mouseUp(mouseAt(layer, centre, false));
                CHECK(engine.state().showMode == showOn);
            }
            rack.setHelpMode(false);
        }
}

TEST_CASE("ws160 bubble: the help of a control of every layer finds its text and stays inside the window",
          "[ws160][bubble]")
{
    JuceFixture fx;
    ShellRig rig;
    auto& shell = *rig.shell;
    auto& layer = shell.helpLayer();
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    const auto check = [&](juce::Component& c)
    {
        layer.showFor(&c);
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleText() == help::textFor(&c));
        CHECK(layer.bubbleText().isNotEmpty());
        CHECK(shell.getLocalBounds().contains(layer.bubbleBounds()));
        const auto anchor = shell.getLocalArea(c.getParentComponent(), c.getBounds());
        CHECK_FALSE(layer.bubbleBounds().intersects(anchor));
        CHECK(layer.getParentComponent() == &shell);
        CHECK_FALSE(layer.isOnDesktop());
        layer.hide();
    };
    shell.openSettings(SettingsSection::Appearance);
    rig.tick();
    check(shell.settings().closeButton());
    REQUIRE(shell.settings().densityButton(Density::Touch) != nullptr);
    check(*shell.settings().densityButton(Density::Touch));
    shell.closeSettings();
    shell.openPalette();
    check(shell.palette().searchBox());
    shell.closePalette();
    shell.openPairing();
    rig.tick();
    check(shell.pairing().closeButton());
    shell.closePairing();
    shell.showCloseView(allChoicesView());
    check(*shell.closeButton(3));
    shell.hideClosePanel();
    CHECK(juce::Desktop::getInstance().getNumComponents() == desktopBefore);
}

// =====================================================================================================================
// WS-160, ronda 2 (QA): el modo ayuda no puede quedar sin salida (H1), PANICO funciona siempre con cualquier capa
// abierta (H2, H5), el ojo de WS-155 en la ventana (H4) y el teclado en modo ayuda (H6).
// =====================================================================================================================
namespace
{
enum class LayerKind
{
    Settings,
    Palette,
    Pairing,
    Close,
    Strip
};

const char* layerName(LayerKind k)
{
    switch (k)
    {
    case LayerKind::Settings:
        return "ajustes";
    case LayerKind::Palette:
        return "paleta";
    case LayerKind::Pairing:
        return "emparejado";
    case LayerKind::Close:
        return "cierre";
    case LayerKind::Strip:
        return "franja de conexion";
    }
    return "";
}

void openLayer(ShellRig& rig, LayerKind kind)
{
    switch (kind)
    {
    case LayerKind::Settings:
        rig.shell->openSettings(SettingsSection::Midi);
        REQUIRE(rig.shell->settingsVisible());
        break;
    case LayerKind::Palette:
        rig.shell->openPalette();
        REQUIRE(rig.shell->paletteVisible());
        break;
    case LayerKind::Pairing:
        rig.shell->openPairing();
        REQUIRE(rig.shell->pairingVisible());
        break;
    case LayerKind::Close:
        rig.shell->showCloseView(allChoicesView());
        REQUIRE(rig.shell->closePanelVisible());
        break;
    case LayerKind::Strip:
        rig.shell->setInputsProvider([] { return lostLink(true); });
        rig.tick();
        REQUIRE(rig.shell->bannerVisible());
        break;
    }
    rig.tick();
}

const std::vector<LayerKind> kLayers = {LayerKind::Settings, LayerKind::Palette, LayerKind::Pairing, LayerKind::Close,
                                        LayerKind::Strip};

void panicOff(ShellRig& rig)
{
    REQUIRE(rig.engine->setPanic(false) == CommandResult::Ok);
    rig.engine->update(0.1);
    rig.tick();
}
} // namespace

TEST_CASE("ws160 panic: the button is reachable with each of the five layers open (real dispatch), Normal and Touch, "
          "with and without SHOW and help mode",
          "[ws160][panic][layers]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
        for (const bool show : {false, true})
            for (const bool helpMode : {false, true})
                for (const auto kind : kLayers)
                {
                    ShellRig rig(d);
                    auto& shell = *rig.shell;
                    rig.setShow(show);
                    openLayer(rig, kind);
                    if (helpMode)
                        shell.rack().setHelpMode(true);
                    INFO(std::string(layerName(kind)) << (d == Density::Touch ? " tactil" : " normal")
                                                      << (show ? " con SHOW" : "") << (helpMode ? " modo ayuda" : ""));
                    auto& panic = shell.rack().topBar().panicButton();
                    REQUIRE(panic.isVisible());
                    const auto centre = rig.centreOf(panic);
                    // El toque llega al botón y no al velo ni a la capa de ayuda.
                    CHECK(shell.getComponentAt(centre) == &panic);
                    auto* target = shell.getComponentAt(centre);
                    REQUIRE(target == &panic);
                    const auto local = panic.getLocalPoint(&shell, centre);
                    target->mouseDown(mouseAt(*target, local));
                    target->mouseUp(mouseAt(*target, local, false));
                    CHECK(rig.engine->state().panic.on);
                    CHECK_FALSE(shell.rack().helpMode());
                    // Y el velo sigue cubriendo todo lo demás: el botón de SHOW no es alcanzable bajo la capa.
                    if (kind == LayerKind::Palette || kind == LayerKind::Pairing || kind == LayerKind::Close)
                        CHECK(shell.getComponentAt(rig.centreOf(shell.rack().topBar().showSwitch())) !=
                              &shell.rack().topBar().showSwitch());
                }
}

TEST_CASE("ws160 panic: the shortcut is served before any layer, also through the layers' own key listener",
          "[ws160][panic][layers]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
        for (const bool show : {false, true})
            for (const bool helpMode : {false, true})
                for (const auto kind : kLayers)
                {
                    ShellRig rig(d);
                    auto& shell = *rig.shell;
                    rig.setShow(show);
                    openLayer(rig, kind);
                    INFO(std::string(layerName(kind)) << (d == Density::Touch ? " tactil" : " normal")
                                                      << (show ? " con SHOW" : "") << (helpMode ? " modo ayuda" : ""));
                    if (kind == LayerKind::Strip)
                    {
                        // Con el enlace perdido no hay a quién mandar el pánico: el atajo se atiende (no llega a
                        // ninguna otra capa) y avisa, como siempre.
                        if (helpMode)
                            shell.rack().setHelpMode(true);
                        CHECK(shell.keyPressed(panicKey()));
                        CHECK_FALSE(rig.engine->state().panic.on);
                        CHECK(shell.noticeVisible());
                        CHECK(shell.noticeText().contains("Sin conexi\xC3\xB3n"));
                        continue;
                    }
                    // 1. por la ventana (el foco no estaba en ninguna capa)
                    if (helpMode)
                        shell.rack().setHelpMode(true);
                    CHECK(shell.keyPressed(panicKey()));
                    CHECK(rig.engine->state().panic.on);
                    CHECK_FALSE(shell.rack().helpMode());
                    panicOff(rig);
                    // 2. por el escucha de las capas, que JUCE consulta antes que su keyPressed (el foco está en la
                    // capa o en su campo de texto: la paleta consume todas las teclas)
                    if (helpMode)
                        shell.rack().setHelpMode(true);
                    juce::Component* focused = &shell;
                    if (kind == LayerKind::Palette)
                        focused = &shell.palette().searchBox();
                    else if (kind == LayerKind::Settings)
                        focused = &shell.settings();
                    CHECK(shell.helpEscapeListener().keyPressed(panicKey(), focused));
                    CHECK(rig.engine->state().panic.on);
                    CHECK_FALSE(shell.rack().helpMode());
                    // Una tecla que se escribe (Espacio sin modificador) no es el atajo: el campo de texto sigue
                    // escribiendo.
                    CHECK_FALSE(
                        shell.helpEscapeListener().keyPressed(juce::KeyPress(juce::KeyPress::spaceKey), focused));
                }
}

TEST_CASE("ws160 panic: with the close dialog open the shortcut arms and turns the panic off; the dialog stays",
          "[ws160][panic][layers]")
{
    JuceFixture fx;
    ShellRig rig;
    auto& shell = *rig.shell;
    shell.showCloseView(allChoicesView());
    CHECK(shell.keyPressed(panicKey()));
    CHECK(rig.engine->state().panic.on);
    CHECK(shell.closePanelVisible());
    CHECK(shell.keyPressed(panicKey())); // arma
    CHECK(rig.engine->state().panic.on);
    CHECK(shell.keyPressed(panicKey())); // apaga
    CHECK_FALSE(rig.engine->state().panic.on);
    CHECK(shell.closePanelVisible()); // el diálogo no se cerró ni se ejecutó ninguna opción
}

TEST_CASE(
    "ws160 help mode: it turns itself off when the Rack disappears and the layer never intercepts without an exit",
    "[ws160][mode][exit]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        auto& shell = *rig.shell;
        auto& layer = shell.helpLayer();
        // H1: se pierde el estado del motor con el modo ayuda activo.
        shell.rack().setHelpMode(true);
        REQUIRE(layer.isVisible());
        shell.setInputsProvider([] { return lostLink(false); });
        rig.tick();
        CHECK_FALSE(shell.rack().isVisible());
        CHECK_FALSE(shell.rack().helpMode());
        CHECK_FALSE(layer.mode());
        CHECK_FALSE(layer.isVisible());
        CHECK_FALSE(shell.rack().modeBar().helpButton().isToggled());
        // Vuelve el estado: no se reactiva solo.
        shell.setInputsProvider([] { return ShellInputs{}; });
        rig.tick();
        CHECK(shell.rack().isVisible());
        CHECK_FALSE(shell.rack().helpMode());

        // Con enlace perdido pero con estado (franja) el Rack sigue a la vista y el modo también.
        shell.rack().setHelpMode(true);
        shell.setInputsProvider([] { return lostLink(true); });
        rig.tick();
        CHECK(shell.rack().helpMode());
        shell.rack().setHelpMode(false);
        shell.setInputsProvider([] { return ShellInputs{}; });
        rig.tick();

        // En cualquier caso, sin «?» a la vista la capa no recoge toques (red de seguridad).
        shell.rack().setHelpMode(true);
        CHECK(layer.hitTest(5, 400));
        shell.rack().modeBar().setVisible(false);
        CHECK_FALSE(layer.hitTest(5, 400));
        shell.rack().modeBar().setVisible(true);
        CHECK(layer.hitTest(5, 400));
        shell.rack().setVisible(false);
        CHECK_FALSE(layer.hitTest(5, 400));
        shell.rack().setVisible(true);
        shell.rack().setHelpMode(false);
    }
}

TEST_CASE("ws160 help mode: the eye of a Rack card shows its help inside the window and opens nothing",
          "[ws160][mode][eye]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d, 1920, 1080);
        auto& shell = *rig.shell;
        rig.engine->setHasEditor(PluginId{3}, true);
        rig.tick();
        PluginCardView* card = nullptr;
        for (int i = 0; i < shell.rack().columnCount() && card == nullptr; ++i)
            card = shell.rack().column(i)->cards().cardFor(PluginId{3});
        REQUIRE(card != nullptr);
        auto& eye = card->eyeButton();
        const auto callsBefore = rig.engine->editorCalls().size();
        shell.rack().setHelpMode(true);
        auto& layer = shell.helpLayer();
        const auto centre = shell.getLocalArea(&eye, eye.getLocalBounds()).getCentre();
        CHECK(shell.getComponentAt(centre) == &layer);
        tap(layer, centre);
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleOwner() == &eye);
        CHECK(layer.bubbleText() == help::textFor(&eye));
        CHECK(layer.bubbleText().contains("ventana flotante"));
        CHECK(rig.engine->editorCalls().size() == callsBefore);
        CHECK(shell.rack().floatingCount() == 0);
        shell.rack().setHelpMode(false);
        CHECK(shell.getComponentAt(centre) == &eye); // fuera del modo, el toque llega al ojo
    }
}

TEST_CASE("ws160 help mode: Enter, Space and Tab run nothing, also with a focused control", "[ws160][mode][keys]")
{
    JuceFixture fx;
    const juce::KeyPress enter(juce::KeyPress::returnKey);
    const juce::KeyPress space(juce::KeyPress::spaceKey);
    const juce::KeyPress tab(juce::KeyPress::tabKey);
    ShellRig rig;
    auto& shell = *rig.shell;
    auto& layer = shell.helpLayer();

    // Fuera del modo ayuda nada se traga.
    CHECK_FALSE(layer.keyPressed(enter));
    CHECK_FALSE(shell.helpEscapeListener().keyPressed(enter, &shell));

    // La capa tiene el foco del teclado en modo ayuda y se traga esas teclas, pero no el atajo de PANICO (con
    // modificador).
    shell.rack().setHelpMode(true);
    CHECK(layer.getWantsKeyboardFocus());
    CHECK(layer.keyPressed(enter));
    CHECK(layer.keyPressed(space));
    CHECK(layer.keyPressed(tab));
    CHECK_FALSE(layer.keyPressed(panicKey()));
    CHECK_FALSE(layer.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // sube a la ventana
    CHECK(shell.keyPressed(enter));
    CHECK(shell.keyPressed(space));
    shell.rack().setHelpMode(false);
    CHECK_FALSE(layer.getWantsKeyboardFocus());

    // Diálogo de cierre: «Guardar y salir» está enfocado por defecto y Intro lo ejecutaría.
    std::vector<CloseAction> chosen;
    shell.onCloseAction = [&chosen](CloseAction a) { chosen.push_back(a); };
    shell.showCloseView(allChoicesView());
    shell.rack().setHelpMode(true);
    CHECK(shell.helpEscapeListener().keyPressed(enter, shell.closeButton(0)));
    CHECK(shell.helpEscapeListener().keyPressed(space, shell.closeButton(0)));
    CHECK(shell.keyPressed(enter)); // ni siquiera llega al panel
    CHECK(chosen.empty());
    CHECK(shell.closePanelVisible());
    shell.rack().setHelpMode(false);
    shell.hideClosePanel();

    // Paleta: Intro ejecutaría la fila elegida.
    shell.openPalette();
    REQUIRE_FALSE(shell.palette().results().empty());
    shell.rack().setHelpMode(true);
    CHECK(shell.helpEscapeListener().keyPressed(enter, &shell.palette().searchBox()));
    CHECK(shell.keyPressed(enter));
    CHECK(shell.paletteVisible()); // no se ejecutó ni se cerró
    shell.rack().setHelpMode(false);
    shell.closePalette();
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-194: en el modo «?», el lienzo de la Cadena explica el nodo o el cable señalado; el fondo da el texto general.
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
juce::String utf8(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

/// Un punto (coordenadas del Rack) del lienzo que, con el Rack tal como está (fuera del modo ayuda), cae sobre el
/// propio lienzo y no sobre uno de sus hijos (ON/BYP, ojo), y donde `want` acepta lo que hay bajo él.
juce::Point<int> pointOnCanvas(RackView& rack, ChainView& chain, const std::function<bool(const Hit&)>& want)
{
    auto& canvas = chain.canvas();
    const auto visible = visibleIn(rack, canvas);
    for (int y = visible.getY(); y < visible.getBottom(); y += 3)
        for (int x = visible.getX(); x < visible.getRight(); x += 3)
        {
            const juce::Point<int> p{x, y};
            if (help::ownerOf(rack.getComponentAt(p)) != &canvas)
                continue;
            const auto local = canvas.getLocalPoint(&rack, p);
            if (want(canvas.hitAt({local.x, local.y})))
                return p;
        }
    FAIL("no hay un punto del lienzo con lo pedido");
    return {};
}

/// Rig con la Cadena del primer canal con un envío a un bus y una suma: entrada, trim, plugins, suma, envío y salida.
struct ChainRig
{
    explicit ChainRig(Density d) : rig(d)
    {
        rig.rack->showMode(Mode::Chain);
        REQUIRE(rig.rack->chainVisible());
        chain = rig.rack->chainView();
        (void)rig.engine->addBus("Bus de prueba", 2);
        ChannelId bus;
        for (const auto& c : rig.engine->state().channels)
            if (c.bus)
                bus = c.id;
        REQUIRE(bus.isValid());
        const auto first = rig.engine->state().channels[0].id;
        REQUIRE(rig.engine->addSend(first, SendTarget::toBus(bus), false) == CommandResult::Ok);
        chain->setChannel(first);
        REQUIRE(rig.engine->addSumNode(first) == CommandResult::Ok); // WS-203: sin botón «Suma»
        chain->refresh();
    }
    Rig rig;
    ChainView* chain = nullptr;
};
} // namespace

TEST_CASE("ws194 help mode: over a node of each kind the Chain bubble explains that node, not the canvas",
          "[ws194][bubble][chain]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ChainRig cr(d);
        auto& rack = *cr.rig.rack;
        auto& layer = rack.helpLayer();
        auto& canvas = cr.chain->canvas();
        const auto general = help::textFor(&canvas);
        REQUIRE(general.isNotEmpty());

        std::set<HelpTopic> topics;
        for (const auto& node : cr.chain->state().nodes)
        {
            INFO(node.label);
            // Se desplaza el lienzo hasta el nodo y se busca un punto sobre él antes de entrar en el modo (la capa
            // taparía el árbol).
            const auto* box = canvas.geometry().find(node.id);
            REQUIRE(box != nullptr);
            cr.chain->scrollTo(std::max(0, box->rect.x - 20), std::max(0, box->rect.y - 20));
            const auto id = node.id;
            const auto p =
                pointOnCanvas(rack, *cr.chain, [id](const Hit& h)
                              { return h.kind != HitKind::None && h.kind != HitKind::Edge && h.node == id; });
            rack.setHelpMode(true);
            layer.mouseMove(mouseAt(layer, p, false));
            REQUIRE(layer.bubbleVisible());
            const auto& help = helpForNode(node, cr.chain->state().isBus);
            topics.insert(help.topic);
            CHECK(layer.bubbleOwner() == &canvas);
            CHECK(layer.bubbleText().startsWith(utf8(help.title)));
            CHECK(layer.bubbleText().contains(utf8(help.shortText)));
            CHECK(layer.bubbleText().contains(utf8(help.longText)));
            CHECK(layer.bubbleText().contains(utf8(node.label)));
            CHECK(layer.bubbleText() != general);
            CHECK(rack.getLocalBounds().contains(layer.bubbleBounds()));
            const auto nodeRect =
                rack.getLocalArea(&canvas, juce::Rectangle<int>(box->rect.x, box->rect.y, box->rect.w, box->rect.h));
            CHECK_FALSE(layer.bubbleBounds().intersects(nodeRect.getIntersection(visibleIn(rack, canvas))));
            rack.setHelpMode(false);
        }
        // WS-163 (a): antes Input, Output, Plugin, Sum, Send y Trim; el lienzo ya no dibuja Salida, envíos ni fader y
        // sí el fin de canal (Pre).
        for (const auto topic : {HelpTopic::Input, HelpTopic::Plugin, HelpTopic::Sum, HelpTopic::Pre})
            CHECK(topics.count(topic) == 1);
    }
}

TEST_CASE("ws194 help mode: over a cable the bubble says what it connects; over the background it is the general text",
          "[ws194][bubble][chain]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ChainRig cr(d);
        auto& rack = *cr.rig.rack;
        auto& layer = rack.helpLayer();
        auto& canvas = cr.chain->canvas();
        const auto general = help::textFor(&canvas);
        const auto edgePoint =
            pointOnCanvas(rack, *cr.chain, [](const Hit& h) { return h.kind == HitKind::Edge && h.edge >= 0; });
        const auto backgroundPoint =
            pointOnCanvas(rack, *cr.chain, [](const Hit& h) { return h.kind == HitKind::None; });
        const auto edgeLocal = canvas.getLocalPoint(&rack, edgePoint);
        const auto edgeIndex = canvas.hitAt({edgeLocal.x, edgeLocal.y}).edge;
        const auto& edge = cr.chain->state().edges[static_cast<std::size_t>(edgeIndex)];
        const auto* from = cr.chain->state().findNode(edge.from);
        const auto* to = cr.chain->state().findNode(edge.to);
        REQUIRE(from != nullptr);
        REQUIRE(to != nullptr);

        rack.setHelpMode(true);
        layer.mouseMove(mouseAt(layer, edgePoint, false));
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleText() != general);
        CHECK(layer.bubbleText().startsWith("Cable"));
        CHECK(layer.bubbleText().contains(utf8(from->label)));
        CHECK(layer.bubbleText().contains(utf8(to->label)));
        CHECK(rack.getLocalBounds().contains(layer.bubbleBounds()));

        // El fondo: el texto general, y al pasar de un cable al fondo y de vuelta no se queda con el anterior.
        layer.mouseMove(mouseAt(layer, backgroundPoint, false));
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleText() == general);
        layer.mouseMove(mouseAt(layer, edgePoint, false));
        CHECK(layer.bubbleText() != general);
        layer.mouseMove(mouseAt(layer, backgroundPoint, false));
        CHECK(layer.bubbleText() == general);
        // Tocar (no sólo pasar) da lo mismo y no ejecuta nada del lienzo: no selecciona el cable.
        layer.mouseDown(mouseAt(layer, edgePoint));
        CHECK(layer.bubbleText() != general);
        CHECK(cr.chain->selectedEdge() < 0);
        rack.setHelpMode(false);
    }
}

TEST_CASE("ws194 help mode: the ON/BYP cell and the eye of a plugin keep their own text", "[ws194][bubble][chain]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ChainRig cr(d);
        auto& rack = *cr.rig.rack;
        auto& layer = rack.helpLayer();
        auto& canvas = cr.chain->canvas();
        bool sawCell = false;
        for (const auto& n : cr.chain->state().nodes)
        {
            if (n.kind != ChainNodeKind::Plugin)
                continue;
            auto* cell = canvas.bypassFor(n.id);
            if (cell == nullptr || visibleIn(rack, *cell).isEmpty())
                continue;
            auto* eye = canvas.eyeFor(n.id);
            rack.setHelpMode(true);
            layer.mouseMove(mouseAt(layer, visibleIn(rack, *cell).getCentre(), false));
            REQUIRE(layer.bubbleVisible());
            CHECK(layer.bubbleOwner() == cell);
            CHECK(layer.bubbleText() == help::textFor(cell));
            CHECK(layer.bubbleText() != help::textFor(&canvas));
            if (eye != nullptr && !visibleIn(rack, *eye).isEmpty())
            {
                layer.mouseMove(mouseAt(layer, visibleIn(rack, *eye).getCentre(), false));
                REQUIRE(layer.bubbleVisible());
                CHECK(layer.bubbleOwner() == eye);
                CHECK(layer.bubbleText() == help::textFor(eye));
            }
            rack.setHelpMode(false);
            sawCell = true;
            break;
        }
        CHECK(sawCell);
    }
}

TEST_CASE("ws194 help mode: outside the mode nothing shows over the Chain either, and the long press still explains",
          "[ws194][bubble][chain]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ChainRig cr(d);
        auto& rack = *cr.rig.rack;
        auto& layer = rack.helpLayer();
        auto& canvas = cr.chain->canvas();
        const auto p = pointOnCanvas(rack, *cr.chain, [](const Hit& h) { return h.kind == HitKind::Node; });
        const auto local = canvas.getLocalPoint(&rack, p);
        REQUIRE_FALSE(rack.helpMode());
        canvas.mouseEnter(mouseAt(canvas, local, false));
        canvas.mouseMove(mouseAt(canvas, local, false));
        juce::MessageManager::getInstance()->runDispatchLoopUntil(700);
        CHECK_FALSE(layer.bubbleVisible());
        CHECK_FALSE(layer.isVisible());
        CHECK_FALSE(cr.chain->helpBubbleVisible());
        // La pulsación larga (WS-124) sigue explicando el nodo, sin el modo ayuda.
        REQUIRE(canvas.triggerLongPress(canvas.hitAt({local.x, local.y})));
        CHECK(cr.chain->helpBubbleVisible());
    }
}

TEST_CASE("ws194 help: the texts that talk about showing help say it needs the question mark", "[ws194][help]")
{
    for (const char* id : {"mode.help", "chain.canvas"})
    {
        const auto* e = help::find(id);
        REQUIRE(e != nullptr);
        const auto text = juce::String::fromUTF8(e->text.data(), static_cast<int>(e->text.size()));
        INFO(id);
        CHECK(text.contains(juce::String::fromUTF8("«?»")));
        CHECK(text.length() <= 320);
    }
    for (const auto& e : help::entries())
    {
        const auto text = juce::String::fromUTF8(e.text.data(), static_cast<int>(e.text.size()));
        INFO(std::string(e.id));
        // Sólo `mode.help` nombra el ratón quieto, y para decir que ya no saca burbuja.
        if (e.id != "mode.help")
            CHECK_FALSE(text.containsIgnoreCase("ratón quieto"));
        CHECK_FALSE(text.containsIgnoreCase("ratón parado"));
    }
}

TEST_CASE(
    "ws194 help mode: the real mouseMove path of the layer shows the help of an ordinary control, Rack and window",
    "[ws194][bubble]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        {
            Rig rig(d);
            rig.rack->showMode(Mode::Rack);
            auto& layer = rig.rack->helpLayer();
            rig.rack->setHelpMode(true);
            for (auto* c : {static_cast<juce::Component*>(&rig.rack->column(0)->muteToggle()),
                            static_cast<juce::Component*>(&rig.rack->column(0)->soloToggle()),
                            static_cast<juce::Component*>(&rig.rack->modeBar().modeButton(Mode::Chain))})
            {
                const auto p = rig.rack->getLocalArea(c->getParentComponent(), c->getBounds()).getCentre();
                layer.mouseMove(mouseAt(layer, p, false));
                REQUIRE(layer.bubbleVisible());
                CHECK(layer.bubbleText() == help::textFor(c));
                CHECK(layer.bubbleOwner() == help::ownerOf(c));
                CHECK(rig.rack->getLocalBounds().contains(layer.bubbleBounds()));
            }
            rig.rack->setHelpMode(false);
            CHECK_FALSE(layer.bubbleVisible());
        }
        {
            ShellRig rig(d);
            auto& shell = *rig.shell;
            auto& layer = shell.helpLayer();
            auto& mute = shell.rack().column(0)->muteToggle();
            shell.rack().setHelpMode(true);
            layer.mouseMove(mouseAt(layer, rig.centreOf(mute), false));
            REQUIRE(layer.bubbleVisible());
            CHECK(layer.bubbleText() == help::textFor(&mute));
            CHECK(shell.getLocalBounds().contains(layer.bubbleBounds()));
            shell.rack().setHelpMode(false);
        }
    }
}

TEST_CASE("ws194 help: no per-point Chain bubble is longer than 320 characters, for every node kind and the cables",
          "[ws194][help]")
{
    constexpr int kMaxChars = 320;
    ChainState state;
    state.valid = true;
    const ChainNodeKind kinds[] = {ChainNodeKind::Input, ChainNodeKind::External, ChainNodeKind::Plugin,
                                   ChainNodeKind::Sum,   ChainNodeKind::Send,     ChainNodeKind::Pre,
                                   ChainNodeKind::Trim,  ChainNodeKind::Output};
    int i = 0;
    for (const auto kind : kinds)
        for (const bool bus : {false, true})
        {
            ChainNodeView n;
            n.id = makeNodeId(NodeSpace::Plugin, ++i);
            n.kind = kind;
            n.label = "Compresor voz"; // un nombre de longitud normal
            const auto text = nodeHoverText(n, bus);
            INFO(text);
            CHECK(utf8Length(text) <= kMaxChars);
            CHECK(utf8Length(text) > 60);
            state.nodes.push_back(n);
        }
    for (const auto port : {InputPort::Main, InputPort::Sidechain})
    {
        ChainEdgeView e;
        e.from = state.nodes[0].id;
        e.to = state.nodes[4].id;
        e.port = port;
        const auto text = edgeHoverText(state, e);
        INFO(text);
        CHECK(utf8Length(text) <= kMaxChars);
    }
}

TEST_CASE("ws194 help mode: with the inspector visible the bubble of a node next to it does not cover it",
          "[ws194][bubble][chain]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ChainRig cr(d);
        auto& rack = *cr.rig.rack;
        auto& layer = rack.helpLayer();
        auto& canvas = cr.chain->canvas();
        // Sin selección no hay inspector: no hay nada que evitar.
        cr.chain->clearSelection();
        REQUIRE(canvas.helpAvoid);
        CHECK(canvas.helpAvoid().isEmpty());
        // Con un nodo seleccionado, el inspector se ve y la burbuja de cada nodo lo evita.
        for (const auto& n : cr.chain->state().nodes) // WS-163 (a): antes un envío; ahora el fin de canal
            if (n.kind == ChainNodeKind::Pre)
                cr.chain->selectNode(n.id);
        const auto avoid = canvas.helpAvoid();
        REQUIRE_FALSE(avoid.isEmpty());
        const auto inspector = rack.getLocalArea(&canvas, avoid);
        bool checked = false;
        for (const auto& node : cr.chain->state().nodes)
        {
            INFO(node.label);
            const auto* box = canvas.geometry().find(node.id);
            REQUIRE(box != nullptr);
            cr.chain->scrollTo(std::max(0, box->rect.x - 20), std::max(0, box->rect.y - 20));
            const auto id = node.id;
            const auto p =
                pointOnCanvas(rack, *cr.chain, [id](const Hit& h)
                              { return h.kind != HitKind::None && h.kind != HitKind::Edge && h.node == id; });
            rack.setHelpMode(true);
            layer.mouseMove(mouseAt(layer, p, false));
            REQUIRE(layer.bubbleVisible());
            CHECK_FALSE(layer.bubbleBounds().intersects(inspector));
            checked = true;
            rack.setHelpMode(false);
        }
        CHECK(checked);
    }
}

TEST_CASE("ws194 help: a very long node name is cut in the bubble title and every bubble stays within 320 characters",
          "[ws194][help]")
{
    constexpr int kMaxChars = 320;
    // 64 caracteres con acentos y eñes (cada uno ocupa 2 bytes en UTF-8: contar bytes daría otro resultado).
    const std::string longName = "Compresión ñandú señal árbol ÁÉÍÓÚ üñ-0123456789-abcdefghijklmno";
    REQUIRE(utf8Length(longName) == 64);
    REQUIRE(utf8Length(ellipsize(longName, kHoverNameMaxChars)) == kHoverNameMaxChars);
    CHECK(ellipsize(longName, kHoverNameMaxChars).ends_with("…"));
    CHECK(ellipsize("corto", kHoverNameMaxChars) == "corto");
    // Un corte nunca parte un carácter de dos bytes.
    CHECK(juce::String::fromUTF8(ellipsize(longName, 9).c_str()).length() == 9);
    ChainState state;
    state.valid = true;
    const ChainNodeKind kinds[] = {ChainNodeKind::Input, ChainNodeKind::External, ChainNodeKind::Plugin,
                                   ChainNodeKind::Sum,   ChainNodeKind::Send,     ChainNodeKind::Pre,
                                   ChainNodeKind::Trim,  ChainNodeKind::Output};
    int i = 0;
    for (const auto kind : kinds)
        for (const bool bus : {false, true})
        {
            ChainNodeView n;
            n.id = makeNodeId(NodeSpace::Plugin, ++i);
            n.kind = kind;
            n.label = longName;
            const auto text = nodeHoverText(n, bus);
            INFO(text);
            CHECK(utf8Length(text) <= kMaxChars);
            CHECK(text.find("…") != std::string::npos);
            CHECK(text.find(longName) == std::string::npos);
            state.nodes.push_back(n);
        }
    for (const auto port : {InputPort::Main, InputPort::Sidechain})
    {
        ChainEdgeView e;
        e.from = state.nodes[0].id;
        e.to = state.nodes[4].id;
        e.port = port;
        const auto text = edgeHoverText(state, e);
        INFO(text);
        CHECK(utf8Length(text) <= kMaxChars);
        CHECK(text.find(longName) == std::string::npos);
    }
}
