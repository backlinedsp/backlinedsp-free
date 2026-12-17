// WS-179 (b), «PÁNICO funciona siempre», escritorio, con widgets JUCE sin ventana (nada en el escritorio) sobre
// MockEngine:
//  F2  Ctrl/Cmd+Espacio con CUALQUIER campo de texto de la ventana enfocado activa el pánico y no escribe un espacio
//      (despacho de la tecla por la ruta de JUCE, un contexto tras otro; el Espacio sin modificador sigue
//      escribiéndose);
//  F4  una ventana flotante de editor nunca queda sobre PÁNICO, SHOW ni los cues: al colocarse (también la posición
//      recordada), al arrastrarla, al redimensionarla y cuando la ventana principal se mueve;
//  F6  el atajo con un menú emergente abierto lo cierra y activa el pánico sin ejecutar el elemento resaltado.
// Las pulsaciones llaman a los manejadores de JUCE (nunca entrada simulada del sistema). Para la tecla se reproduce el
// recorrido de `ComponentPeer::handleKeyPress` (juce_ComponentPeer.cpp:196: el componente con el foco y sus padres, con
// los KeyListener de cada uno antes que su `keyPressed`): no se crea ningún peer (sería una ventana nativa) y los
// KeyListener de un componente no se pueden enumerar desde fuera, así que aquí se recorre `keyPressed` hacia arriba y
// los escuchas propios (paleta, menú) se prueban por su manejador. Nombres de TEST_CASE sólo ASCII.

#include "Ws087Support.h"

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/rack/EyeLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <set>
#include <span>
#include <string>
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

struct ShellRig
{
    explicit ShellRig(Density d = Density::Normal, int width = 1366, int height = 900)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        for (const std::uint32_t id : {3u, 4u, 2u})
            engine->setHasEditor(PluginId{id}, true);
        engine->setDiagnosticsFolder("C:/Prueba/BacklineDSP/diagnostics");
        AppShellOptions o;
        o.density = d;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->rack().setPluginLibrary(&library, tmp.path / "datos");
        shell->setTextFocusProbe([] { return true; }); // como en la app: un campo de texto tiene el foco
        SettingsInfo info;
        info.dataDir = "C:/Prueba/BacklineDSP";
        info.noticesPath = "C:/Prueba/BacklineDSP/THIRD_PARTY_NOTICES.md";
        shell->setSettingsInfo(info);
        shell->onOpenFolder = [](const std::string&) {};
        shell->onChooseSavePath = [](const std::string&, std::function<void(const std::string&)>) {};
        shell->onOpenNotices = [] {};
        shell->rack().floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        shell->rack().floatingEditors().setDisplayOverride(0);
        shell->rack().floatingEditors().setClockForTests(
            [this] { return clockMs; }); // la vigilancia no depende del reloj real
        shell->setVisible(true);         // sin ventana: sólo la marca de visible
        shell->refresh(now);
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    void panicOff()
    {
        REQUIRE(engine->setPanic(false) == CommandResult::Ok);
        engine->update(0.1);
        tick();
    }
    void setShow(bool on)
    {
        const auto result = engine->setShowMode(on);
        REQUIRE((result == CommandResult::Ok || result == CommandResult::NoChange));
        engine->update(0.1);
        tick();
    }
    RackView& rack()
    {
        return shell->rack();
    }
    FloatingEditors& floats()
    {
        return rack().floatingEditors();
    }
    ws087::TempDir tmp;
    std::unique_ptr<MockEngine> engine;
    ws087::StubLibrary library;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
    juce::uint32 clockMs = 100000; ///< reloj de la vigilancia de flotantes (pruebas)
};

/// El atajo tal como llega de Windows: Ctrl+Espacio con el carácter «espacio» (lo que hace que un TextEditor lo
/// escriba).
juce::KeyPress panicKeyWithChar()
{
    return juce::KeyPress(juce::KeyPress::spaceKey, juce::ModifierKeys(juce::ModifierKeys::commandModifier), ' ');
}

/// El recorrido de `ComponentPeer::handleKeyPress` desde el componente con el foco: él y sus padres, hasta que uno usa
/// la tecla. (Los KeyListener se consultan antes que cada `keyPressed`; ver la nota del archivo.)
bool dispatchKey(juce::Component& focused, const juce::KeyPress& key)
{
    for (auto* target = &focused; target != nullptr; target = target->getParentComponent())
        if (target->keyPressed(key))
            return true;
    return false;
}

void collectFields(juce::Component& c, std::vector<juce::TextEditor*>& out)
{
    for (auto* child : c.getChildren())
    {
        if (auto* editor = dynamic_cast<juce::TextEditor*>(child))
            out.push_back(editor);
        collectFields(*child, out);
    }
}

std::vector<juce::TextEditor*> fieldsOf(juce::Component& root)
{
    std::vector<juce::TextEditor*> out;
    collectFields(root, out);
    return out;
}

PluginId firstPlugin(MockEngine& engine)
{
    for (const auto& c : engine.state().channels)
        if (!c.slots.empty())
            return c.slots.front().id;
    return {};
}

struct Context
{
    std::string name;
    std::function<void(ShellRig&)> open;
    std::size_t minFields; ///< al menos tantos campos en el árbol de la ventana con este contexto abierto
};

std::vector<Context> contexts()
{
    return {
        {"paleta de comandos (busqueda)", [](ShellRig& r) { r.shell->openPalette(); }, 1},
        {"biblioteca (busqueda)", [](ShellRig& r) { r.rack().showPlugins(true); }, 1},
        {"biblioteca, plantillas",
         [](ShellRig& r)
         {
             r.rack().showPlugins(true);
             if (auto* view = r.rack().pluginsView()) // con SHOW el cajón no se abre
                 view->showTab(PluginLibraryView::Tab::Templates);
         },
         1},
        {"plantilla (nombre y descripcion)",
         [](ShellRig& r)
         {
             const auto channel = r.engine->state().channels.front().id;
             // con SHOW la plantilla no se puede crear: el contexto queda sin su panel (no es una infracción)
             if (r.rack().runAction("tplopen:ch" + juce::String(static_cast<int>(channel.value))) != "ok")
                 REQUIRE(r.engine->state().showMode);
         },
         2},
        {"canales, renombrar (nombre)",
         [](ShellRig& r)
         {
             r.rack().showMode(Mode::Channels);
             if (auto* view = r.rack().channelsView())
                 view->openRename();
         },
         2},
        {"cues (renombrar snapshot)", [](ShellRig& r) { r.rack().showMode(Mode::Cues); }, 1},
        {"mapping (filtro)", [](ShellRig& r) { r.rack().showMode(Mode::Mapping); }, 1},
        {"mapping, anadir asignacion (busqueda y numero)",
         [](ShellRig& r)
         {
             r.rack().showMode(Mode::Mapping);
             if (auto* view = r.rack().mappingView())
                 view->openAdd();
         },
         3},
        {"pantalla de plugin (busqueda, valor de parametro y ganancia de entrada, WS-214)",
         [](ShellRig& r)
         {
             const auto first = firstPlugin(*r.engine);
             REQUIRE(first.isValid());
             r.rack().showPluginScreen(true, first);
             REQUIRE(r.rack().pluginScreenVisible());
             std::vector<ParamControl*> controls;
             std::function<void(juce::Component&)> walk = [&](juce::Component& c)
             {
                 for (auto* child : c.getChildren())
                 {
                     if (auto* p = dynamic_cast<ParamControl*>(child))
                         controls.push_back(p);
                     walk(*child);
                 }
             };
             walk(*r.shell);
             REQUIRE_FALSE(controls.empty());
             controls.front()->beginTextEdit(); // abre el campo del valor
             REQUIRE(controls.front()->editingText());
         },
         3},
        {"ajustes, MIDI", [](ShellRig& r) { r.shell->openSettings(SettingsSection::Midi); }, 0},
        {"ajustes, Tablet", [](ShellRig& r) { r.shell->openSettings(SettingsSection::Tablet); }, 0},
        {"ajustes, Apariencia", [](ShellRig& r) { r.shell->openSettings(SettingsSection::Appearance); }, 0},
        {"ajustes, Plugins", [](ShellRig& r) { r.shell->openSettings(SettingsSection::Plugins); }, 0},
        {"ajustes, Datos", [](ShellRig& r) { r.shell->openSettings(SettingsSection::Data); }, 0},
        {"emparejado (codigo de emparejado)", [](ShellRig& r) { r.shell->openPairing(); }, 0},
        {"panel de cortes (WS-153)",
         [](ShellRig& r)
         {
             r.rack().topBar().cutsCounter().onClick();
             REQUIRE(r.rack().cutsPanel().isOpen());
         },
         0},
    };
}

const std::vector<Density> kDensities = {Density::Normal, Density::Touch};
} // namespace

// =====================================================================================================================
// F2
// =====================================================================================================================

TEST_CASE("ws179b F2: a TextField hands the PANIC shortcut to the window and keeps typing for every other key",
          "[ws179b][F2][textfield]")
{
    JuceFixture fx;
    struct Host final : juce::Component, PanicKeyTarget
    {
        bool tryPanicShortcut(const juce::KeyPress& key) override
        {
            ++asked;
            if (key.isKeyCode(juce::KeyPress::spaceKey) && key.getModifiers().isCommandDown())
            {
                ++fired;
                return true;
            }
            return false;
        }
        int asked = 0;
        int fired = 0;
    };
    Host host;
    TextField field;
    host.addAndMakeVisible(field);
    host.setSize(300, 100);
    field.setBounds(0, 0, 200, 40);
    REQUIRE(field.panicTarget() == static_cast<PanicKeyTarget*>(&host));

    CHECK(field.keyPressed(panicKeyWithChar()));
    CHECK(host.fired == 1);
    CHECK(field.getText().isEmpty()); // el espacio NO se escribió

    // La escritura normal no cambia: Espacio sin modificador, letras, Ctrl+A (que el campo atiende él)
    CHECK(field.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey, juce::ModifierKeys(), ' ')));
    CHECK(field.keyPressed(juce::KeyPress('a', juce::ModifierKeys(), 'a')));
    CHECK(field.getText() == " a");
    CHECK(field.keyPressed(juce::KeyPress('a', juce::ModifierKeys(juce::ModifierKeys::commandModifier), 0)));
    CHECK(host.fired == 1); // el resto de teclas se preguntaron pero no eran el atajo
    CHECK(host.asked >= 4);

    // Sin ventana con PÁNICO por encima, el campo es un TextEditor normal (y por eso hace falta la ventana)
    TextField lone;
    lone.setBounds(0, 0, 200, 40);
    CHECK(lone.panicTarget() == nullptr);
    CHECK(lone.keyPressed(panicKeyWithChar()));
    CHECK(lone.getText() == " "); // reproduce F2: sin el puente el campo se come el atajo
}

TEST_CASE("ws179b F2: Ctrl+Space with every text field of every context turns the panic on and types nothing",
          "[ws179b][F2][dispatch]")
{
    JuceFixture fx;
    std::set<std::string> kindsSeen;
    int checked = 0;
    for (const auto d : kDensities)
        for (const bool show : {false, true})
            for (const auto& ctx : contexts())
            {
                ShellRig rig(d);
                rig.setShow(show);
                ctx.open(rig);
                rig.tick();
                const auto fields = fieldsOf(*rig.shell);
                INFO(ctx.name << (d == Density::Touch ? " tactil" : " normal") << (show ? " con SHOW" : ""));
                if (!show) // con SHOW algunas vistas no se abren (el cajón, plantillas): hay menos campos, no más
                    CHECK(fields.size() >= ctx.minFields);
                for (auto* editor : fields)
                {
                    INFO("campo: " << typeid(*editor).name() << " \"" << editor->getTitle().toStdString() << "\"");
                    // Todo campo es un TextField (nunca un TextEditor crudo) y cuelga de la ventana que atiende PÁNICO
                    auto* field = dynamic_cast<TextField*>(editor);
                    REQUIRE(field != nullptr);
                    CHECK(field->panicTarget() == static_cast<PanicKeyTarget*>(rig.shell.get()));
                    kindsSeen.insert(typeid(*editor).name());

                    // 1. Espacio sin modificador: no es el atajo; no toca el pánico
                    editor->setText({}, false);
                    dispatchKey(*editor, juce::KeyPress(juce::KeyPress::spaceKey, juce::ModifierKeys(), ' '));
                    CHECK_FALSE(rig.engine->state().panic.on);

                    // 2. Ctrl/Cmd+Espacio con el carácter «espacio»: lo atiende la ventana y el campo no escribe
                    editor->setText({}, false);
                    CHECK(dispatchKey(*editor, panicKeyWithChar()));
                    rig.engine->update(0.1);
                    CHECK(rig.engine->state().panic.on);
                    CHECK(editor->getText().isEmpty());
                    rig.panicOff();

                    // 3. La misma pulsación sin el carácter (como la construyen las otras pruebas)
                    CHECK(dispatchKey(*editor, keyPressFromChord(KeyChord{Key::Space, true, false, false})));
                    rig.engine->update(0.1);
                    CHECK(rig.engine->state().panic.on);
                    CHECK(editor->getText().isEmpty());
                    rig.panicOff();
                    ++checked;
                }
            }
    WARN("campos comprobados (contextos x densidad x SHOW): " << checked << "; tipos distintos: " << kindsSeen.size());
    CHECK(checked > 100);
    CHECK(kindsSeen.size() >= 3); // el campo común, el de la paleta y el del valor de parámetro como mínimo
}

TEST_CASE("ws179b F2: in the palette the shortcut still fires and the other keys reach the palette (arrows, Enter)",
          "[ws179b][F2][palette]")
{
    JuceFixture fx;
    ShellRig rig;
    rig.shell->openPalette();
    rig.tick();
    auto& search = rig.shell->palette().searchBox();
    CHECK(dispatchKey(search, panicKeyWithChar()));
    rig.engine->update(0.1);
    CHECK(rig.engine->state().panic.on);
    CHECK(search.getText().isEmpty());
    // Escribir sigue funcionando en la paleta
    CHECK(search.keyPressed(juce::KeyPress('p', juce::ModifierKeys(), 'p')));
    CHECK(search.getText() == "p");
}

TEST_CASE("ws179b F2: with the engine link lost the shortcut from a text field warns and does not type",
          "[ws179b][F2][link]")
{
    JuceFixture fx;
    ShellRig rig;
    rig.shell->openPalette();
    rig.tick();
    rig.shell->setInputsProvider(
        []
        {
            ShellInputs in;
            in.connection = ConnectionStatus::Lost;
            in.hasState = true;
            return in;
        });
    rig.tick();
    auto& search = rig.shell->palette().searchBox();
    search.setText({}, false);
    CHECK(dispatchKey(search, panicKeyWithChar()));
    CHECK(search.getText().isEmpty());
    CHECK_FALSE(rig.engine->state().panic.on);
    CHECK(rig.shell->noticeVisible());
    CHECK(rig.shell->noticeText().contains("Sin conexi\xC3\xB3n"));
}

TEST_CASE("ws179b F5: the PANIC help tells the truth about when the shortcut does not arrive", "[ws179b][F5][help]")
{
    const auto* entry = help::find("topbar.panic");
    REQUIRE(entry != nullptr);
    const auto text = juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size()));
    CHECK(text.contains("Ctrl+Espacio"));
    CHECK(text.contains("escribiendo en un campo"));                     // vale con un campo de texto
    CHECK(text.contains("ventana de un plugin"));                        // no llega con el foco en un editor
    CHECK(text.contains(juce::String::fromUTF8("diálogo del sistema"))); // ni con un diálogo del SO
    CHECK(text.contains("pedal MIDI"));                                  // alternativa que no depende del foco
    CHECK(text.length() <= 320);
    CHECK_FALSE(text.contains("funciona siempre")); // ya no promete lo que no cumple
}

// =====================================================================================================================
// F6: menús emergentes
// =====================================================================================================================

TEST_CASE("ws179b F6: the context menu of a TextField goes through the PANIC guard, never JUCE's own menu",
          "[ws179b][F6][menu][textfield]")
{
    JuceFixture fx;
    struct Host final : juce::Component, PanicKeyTarget
    {
        bool tryPanicShortcut(const juce::KeyPress&) override
        {
            return false;
        }
    };
    Host host;
    TextField field;
    host.addAndMakeVisible(field);
    field.setBounds(0, 0, 200, 40);
    field.setText("abc", false);
    int shown = 0;
    int items = 0;
    juce::PopupMenu::Options seen;
    std::function<void(int)> done;
    field.menuRunner = [&](juce::PopupMenu menu, const juce::PopupMenu::Options& o, std::function<void(int)> cb)
    {
        ++shown;
        items = menu.getNumItems();
        seen = o;
        done = std::move(cb);
    };
    const auto time = juce::Time::getCurrentTime();
    const auto event = [&](juce::ModifierKeys mods)
    {
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {10.0f, 10.0f}, mods, 1.0f, 0.0f,
                                0.0f, 0.0f, 0.0f, &field, &field, time, {10.0f, 10.0f}, time, 1, false);
    };
    // botón derecho: el menú sale por el runner (en la app, showMenuPanicSafe), con los elementos estándar del editor
    field.mouseDown(event(juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier)));
    CHECK(shown == 1);
    CHECK(items >= 5); // cortar, copiar, pegar, borrar, seleccionar todo (y deshacer si hay gestor)
    CHECK(seen.getTargetComponent() == &field); // ancla: la guarda busca la ventana con PÁNICO desde aquí
    REQUIRE(done != nullptr);
    done(juce::StandardApplicationCommandIDs::selectAll); // el elemento elegido se aplica al campo
    CHECK(field.getHighlightedText() == "abc");
    done(0); // cerrar sin elegir no hace nada
    // con el botón izquierdo sigue siendo un clic normal de campo de texto: no abre ningún menú
    field.mouseDown(event(juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier)));
    CHECK(shown == 1);
}

TEST_CASE("ws179b F6: the shortcut seen from an open menu turns the panic on and does not run anything",
          "[ws179b][F6][menu]")
{
    JuceFixture fx;
    ShellRig rig;
    auto* anchor = &rig.rack().topBar().panicButton(); // cualquier componente de la ventana (el destino de un menú)
    // otra tecla: del menú
    CHECK_FALSE(menuPanicKey(anchor, juce::KeyPress(juce::KeyPress::downKey)));
    CHECK_FALSE(menuPanicKey(anchor, juce::KeyPress(juce::KeyPress::spaceKey, juce::ModifierKeys(), ' ')));
    CHECK_FALSE(rig.engine->state().panic.on);
    // el atajo: lo atiende la ventana y se cierran los menús (sin elegir nada)
    CHECK(menuPanicKey(anchor, panicKeyWithChar()));
    rig.engine->update(0.1);
    CHECK(rig.engine->state().panic.on);
    // sin ventana con PÁNICO por encima del destino: el menú es el de JUCE
    juce::Component loose;
    CHECK_FALSE(menuPanicKey(&loose, panicKeyWithChar()));
    CHECK_FALSE(menuPanicKey(nullptr, panicKeyWithChar()));
}

TEST_CASE("ws179b F6: the menu guard hooks the modal window of a menu and goes away with it", "[ws179b][F6][menu]")
{
    JuceFixture fx;
    ShellRig rig;
    const int before = detail::liveMenuGuards();
    // Un componente modal en lugar de una ventana de menú real (que sería una ventana de escritorio)
    juce::Component fakeMenu;
    fakeMenu.setSize(100, 100);
    std::vector<juce::Component*> modalBefore;
    for (int i = 0; i < juce::Component::getNumCurrentlyModalComponents(); ++i)
        modalBefore.push_back(juce::Component::getCurrentlyModalComponent(i));
    // sin ventana modal nueva no se engancha nada
    CHECK_FALSE(detail::installMenuGuard(rig.rack().topBar().panicButton(), modalBefore));
    CHECK(detail::liveMenuGuards() == before);
    fakeMenu.enterModalState(false);
    REQUIRE(fakeMenu.isCurrentlyModal());
    CHECK(detail::installMenuGuard(rig.rack().topBar().panicButton(), modalBefore));
    CHECK(detail::liveMenuGuards() == before + 1);
    CHECK(detail::guardListenersOn(&fakeMenu) == 1);
    // Idempotente: una ventana que ya tiene guarda (la puso el LookAndFeel al nacer) no recibe una segunda
    CHECK(detail::installMenuGuard(rig.rack().topBar().panicButton(), modalBefore));
    CHECK(detail::liveMenuGuards() == before + 1);
    // La guarda vive lo que la ventana (sin temporizador): al destruirse la ventana se va con ella y no deja registro.
    fakeMenu.exitModalState(0);
    CHECK(detail::liveMenuGuards() == before + 1);
}

TEST_CASE("ws179b F6: the menu guard goes away when its window is destroyed", "[ws179b][F6][menu]")
{
    JuceFixture fx;
    ShellRig rig;
    const int before = detail::liveMenuGuards();
    std::vector<juce::Component*> modalBefore;
    for (int i = 0; i < juce::Component::getNumCurrentlyModalComponents(); ++i)
        modalBefore.push_back(juce::Component::getCurrentlyModalComponent(i));
    auto window = std::make_unique<juce::Component>();
    window->setSize(100, 100);
    const juce::Component* raw = window.get();
    window->enterModalState(false);
    REQUIRE(detail::installMenuGuard(rig.rack().topBar().panicButton(), modalBefore));
    CHECK(detail::liveMenuGuards() == before + 1);
    CHECK(detail::guardListenersOn(raw) == 1);
    window->exitModalState(0);
    window.reset(); // JUCE destruye la ventana del menú: la guarda se retira de ella y se borra en ese mismo instante
    CHECK(detail::liveMenuGuards() == before);
    CHECK(detail::guardListenersOn(raw) == 0); // y no queda registro colgando
}

// =====================================================================================================================
// F4: ventanas flotantes sobre la barra
// =====================================================================================================================

namespace
{
std::vector<juce::Rectangle<int>> zonesOf(ShellRig& rig)
{
    return rig.rack().protectedFloatZones();
}

bool coversZone(const juce::Rectangle<int>& window, const std::vector<juce::Rectangle<int>>& zones)
{
    return std::any_of(zones.begin(), zones.end(), [&](const auto& z) { return window.intersects(z); });
}

juce::Rectangle<int> windowOf(ShellRig& rig, std::uint32_t id)
{
    const auto p = rig.engine->pluginDetail(PluginId{id}).placement;
    return {p.x, p.y, p.width, p.height};
}

/// Abre la flotante de `id` por el camino real (`open`), toma la colocación que se mandó al motor y simula que la
/// ventana nace ahí con su tamaño natural.
juce::Rectangle<int> openFloat(ShellRig& rig, std::uint32_t id, int w = 480, int h = 352)
{
    rig.engine->setEditorNaturalSize(PluginId{id}, w, h, true, false);
    REQUIRE(rig.floats().open(PluginId{id}, false) == FloatingEditors::OpenResult::Opened);
    const auto& calls = rig.engine->editorCalls();
    const auto it = std::find_if(calls.rbegin(), calls.rend(),
                                 [&](const auto& c) { return c.kind == Kind::Open && c.plugin.value == id; });
    REQUIRE(it != calls.rend());
    rig.engine->simulateEditorMoved(PluginId{id}, it->placement.x, it->placement.y);
    rig.floats().refresh(true);
    return windowOf(rig, id);
}

/// Deja pasar el tiempo de asentado en el reloj de pruebas y sondea dos veces: la primera lectura anota la caja
/// solapada, la segunda (ya estable) actúa.
void settle(ShellRig& rig)
{
    rig.floats().refresh();
    rig.clockMs += 300;
    rig.floats().refresh();
}
} // namespace

TEST_CASE("ws179b F4: the protected zones are PANIC, SHOW and the cue buttons of the top bar", "[ws179b][F4][zones]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        const auto zones = zonesOf(rig);
        REQUIRE(zones.size() == 5);
        const auto panic = rig.shell->getLocalArea(&rig.rack().topBar(), rig.rack().topBar().panicButton().getBounds());
        bool hasPanic = false;
        for (const auto& z : zones)
            hasPanic = hasPanic || z.contains(panic.getCentre());
        CHECK(hasPanic);
        // sin Rack a la vista (sin estado) no hay nada que proteger
        rig.rack().setVisible(false);
        CHECK(zonesOf(rig).empty());
    }
}

TEST_CASE("ws179b F4: a new floating window is never placed over PANIC, SHOW or the cues", "[ws179b][F4][placement]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        const auto zones = zonesOf(rig);
        // sin la protección, el primer cascada (40, 40) cae sobre la barra: la prueba mide algo real
        const FloatRect cascade = planFloatingWindow(std::nullopt, 0, 0, {{0, 0, 1920, 1040}}, 0);
        REQUIRE(coversZone({cascade.x, cascade.y, 480, 352}, zones));
        std::vector<std::uint32_t> opened;
        for (const std::uint32_t id : {3u, 4u, 2u})
        {
            const auto where = openFloat(rig, id);
            INFO("plugin " << id << " en " << where.toString().toStdString());
            CHECK_FALSE(coversZone(where, zones));
            CHECK(rig.engine->editorCalls().back().focus.bringToFront == false); // sin primer plano
            opened.push_back(id);
        }
        CHECK(rig.floats().count() == 3);
    }
}

TEST_CASE("ws179b F4: the remembered position over PANIC is moved when the window is opened again",
          "[ws179b][F4][placement][remember]")
{
    JuceFixture fx;
    UiPrefs prefs; // en memoria; vive más que la ventana
    ShellRig rig;
    rig.floats().setUiPrefs(&prefs);
    const auto zones = zonesOf(rig);
    REQUIRE(zones.size() == 5);
    // posición «recordada» justo sobre PÁNICO (como si la ventana principal hubiera cambiado de sitio o de tamaño)
    const auto target = zones.back().getCentre();
    const auto key = floatingKey(rig.engine->state(), PluginId{3});
    REQUIRE(key.has_value());
    REQUIRE(prefs.setFloatPosition(*key, SavedWindow{target.x - 100, target.y - 10, 480, 352}));
    REQUIRE(rig.floats().savedPosition(PluginId{3}).has_value());
    // al reabrirla, la posición que se envía ya no cae sobre ninguna zona
    const auto placement = rig.floats().placementFor(PluginId{3});
    INFO("enviada: " << placement.x << "," << placement.y);
    CHECK_FALSE(coversZone({placement.x, placement.y, 480, 352}, zones));
    const auto where = openFloat(rig, 3);
    CHECK_FALSE(coversZone(where, zones));
}

TEST_CASE("ws179b F4: dragging a floating window over PANIC puts it back and warns once per episode",
          "[ws179b][F4][drag]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        std::vector<std::string> notices;
        rig.floats().onStatus = [&](const juce::String& t, NoticeClass) { notices.push_back(t.toStdString()); };
        const auto zones = zonesOf(rig);
        auto where = openFloat(rig, 4);
        REQUIRE_FALSE(coversZone(where, zones));
        const int hidesBefore = static_cast<int>(
            std::count_if(rig.engine->editorCalls().begin(), rig.engine->editorCalls().end(),
                          [](const auto& c) { return c.kind == Kind::Hide || c.kind == Kind::Close; }));

        // El usuario arrastra la ventana por encima de cada zona de la barra, una tras otra
        int moves = 0;
        for (const auto& z : zones)
        {
            const int before = rig.floats().avoidMoves();
            // el usuario suelta la ventana sobre la barra: el motor la publica (el aviso de cambio de estado dispara el
            // refresco de las flotantes) y, ya asentada, el sondeo la aparta
            rig.engine->simulateEditorMoved(PluginId{4}, z.getX() - 20, z.getY() - 10);
            CHECK(rig.floats().avoidMoves() == before); // la primera lectura sólo anota la caja
            settle(rig);
            CHECK(rig.floats().avoidMoves() == before + 1);
            settle(rig); // más sondeos no repiten la orden
            ++moves;
            const auto after = windowOf(rig, 4);
            INFO("zona " << z.toString().toStdString() << " -> ventana " << after.toString().toStdString());
            CHECK_FALSE(coversZone(after, zones));       // recolocada: ya no tapa nada
            CHECK(after.getWidth() == where.getWidth()); // sólo se movió
            CHECK(after.getHeight() == where.getHeight());
            // se reubica, no se oculta ni se cierra
            CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
            CHECK(rig.floats().contains(PluginId{4}));
            // la orden no pide el primer plano
            CHECK(rig.engine->editorCalls().back().kind == Kind::Show);
            CHECK(rig.engine->editorCalls().back().focus.bringToFront == false);
            // quedó libre: el siguiente episodio volverá a avisar
            rig.floats().refresh();
        }
        CHECK(moves == 5);
        CHECK(static_cast<int>(notices.size()) == moves); // un aviso por episodio, nunca más
        CHECK(notices.front().find("PÁNICO") != std::string::npos);
        const int hidesAfter = static_cast<int>(
            std::count_if(rig.engine->editorCalls().begin(), rig.engine->editorCalls().end(),
                          [](const auto& c) { return c.kind == Kind::Hide || c.kind == Kind::Close; }));
        CHECK(hidesAfter == hidesBefore);
    }
}

TEST_CASE("ws179b F4: while the engine has not answered the same move is not sent again (no command spam)",
          "[ws179b][F4][drag]")
{
    JuceFixture fx;
    ShellRig rig;
    const auto zones = zonesOf(rig);
    openFloat(rig, 4);
    const auto panic = zones.back();
    rig.engine->setIgnoreEditorPlacement(PluginId{4},
                                         true); // el motor acepta la orden pero no contesta con el movimiento
    rig.engine->simulateEditorMoved(PluginId{4}, panic.getX() - 20, panic.getY() - 10);
    settle(rig);
    CHECK(rig.floats().avoidMoves() == 1);
    // el estado sigue mostrando la ventana sobre PÁNICO con las mismas coordenadas
    settle(rig);
    settle(rig);
    CHECK(rig.floats().avoidMoves() == 1); // 3 x 300 ms < 1,5 s de espera de respuesta
    // pasado el tiempo sin respuesta, se reintenta una vez más
    rig.clockMs += 2000;
    settle(rig);
    CHECK(rig.floats().avoidMoves() == 2);
}

TEST_CASE(
    "ws179b F4: while the user is still dragging the window is not moved under the hand; it moves once it settles",
    "[ws179b][F4][drag][settle]")
{
    JuceFixture fx;
    ShellRig rig;
    const auto zones = zonesOf(rig);
    openFloat(rig, 4);
    const auto panic = zones.front();
    // El arrastre pasa por la barra con una caja distinta en cada muestra (cada 100 ms, más rápido que el asentado)
    for (int i = 0; i < 12; ++i)
    {
        rig.engine->simulateEditorMoved(PluginId{4}, panic.getX() - 200 + i * 15, panic.getY() - 10 + i);
        rig.clockMs += 100;
        rig.floats().refresh();
        REQUIRE(coversZone(windowOf(rig, 4), zones)); // sigue donde la lleva la mano
    }
    CHECK(rig.floats().avoidMoves() == 0);
    // Suelta: la caja ya no cambia y, pasado el asentado, se aparta una sola vez
    settle(rig);
    CHECK(rig.floats().avoidMoves() == 1);
    CHECK_FALSE(coversZone(windowOf(rig, 4), zones));
}

TEST_CASE("ws179b F4: an engine that keeps answering with other overlapping boxes ends up hiding the window, visibly",
          "[ws179b][F4][drag][retries][hide]")
{
    JuceFixture fx;
    ShellRig rig;
    std::vector<std::string> notices;
    rig.floats().onStatus = [&](const juce::String& t, NoticeClass) { notices.push_back(t.toStdString()); };
    const auto zones = zonesOf(rig);
    const auto panic = zones.front();
    openFloat(rig, 4);
    rig.engine->setIgnoreEditorPlacement(PluginId{4}, true); // acepta la orden y no mueve nada
    for (int i = 0; i < 10; ++i)                             // el motor la deja cada vez en otro sitio solapado
    {
        rig.engine->simulateEditorMoved(PluginId{4}, panic.getX() - 200 + i * 9, panic.getY() - 10);
        settle(rig);
    }
    CHECK(rig.floats().avoidMoves() == 3); // tope de intentos por episodio
    // PANICO accesible va por delante: al agotar los intentos la ventana se OCULTA (nunca queda tapando sin estado)
    CHECK(rig.floats().isPanicHidden(PluginId{4}));
    CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Hidden);
    CHECK(rig.floats().contains(PluginId{4})); // sigue en el conjunto: el editor no se cerró
    CHECK(rig.rack().panicHiddenChip().isVisible());
    int hiddenNotices = 0;
    for (const auto& n : notices)
        hiddenNotices += n.find("oculta") != std::string::npos ? 1 : 0;
    CHECK(hiddenNotices == 1); // y se avisa una vez
    // recuperada desde el ojo cuando el motor vuelve a obedecer
    rig.engine->setIgnoreEditorPlacement(PluginId{4}, false);
    CHECK(rig.rack().toggleFloatingEditor(PluginId{4}) == FloatingEditors::ToggleResult::Opened);
    CHECK_FALSE(rig.floats().isPanicHidden(PluginId{4}));
    CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK_FALSE(coversZone(windowOf(rig, 4), zones));
    CHECK_FALSE(rig.rack().panicHiddenChip().isVisible());
    // y el siguiente episodio vuelve a intentarlo con normalidad
    rig.engine->simulateEditorMoved(PluginId{4}, panic.getX() - 200, panic.getY() - 10);
    settle(rig);
    CHECK(rig.floats().avoidMoves() == 4);
}

TEST_CASE("ws179b F4: resizing a floating window until it covers PANIC moves it", "[ws179b][F4][resize]")
{
    JuceFixture fx;
    ShellRig rig;
    const auto zones = zonesOf(rig);
    const auto where = openFloat(rig, 3, 300, 200);
    REQUIRE_FALSE(coversZone(where, zones));
    // La esquina superior izquierda no se mueve, pero la ventana se estira hasta cubrir PÁNICO y SHOW
    rig.engine->simulateEditorMoved(PluginId{3}, 700, 100);
    rig.floats().refresh();
    REQUIRE_FALSE(coversZone(windowOf(rig, 3), zones));
    rig.engine->simulateEditorResized(PluginId{3}, 1200, 500);
    REQUIRE(windowOf(rig, 3).getRight() > zones.back().getX());
    REQUIRE(rig.floats().avoidMoves() == 0);
    rig.engine->simulateEditorMoved(PluginId{3}, 700, 30); // el borde de arriba sube bajo la barra
    settle(rig);
    CHECK_FALSE(coversZone(windowOf(rig, 3), zones));
    CHECK(windowOf(rig, 3).getWidth() == 1200);
    CHECK(rig.floats().avoidMoves() == 1);
}

TEST_CASE("ws179b F4: moving the main window over a floating window moves the floating window",
          "[ws179b][F4][mainwindow]")
{
    JuceFixture fx;
    ShellRig rig;
    const auto zonesBefore = zonesOf(rig);
    const auto where = openFloat(rig, 2, 400, 300);
    REQUIRE_FALSE(coversZone(where, zonesBefore));
    // La ventana principal se arrastra para que su barra caiga sobre la flotante (que no se ha movido)
    rig.shell->setTopLeftPosition(where.getX() - 200, where.getY() - 20);
    const auto zonesAfter = zonesOf(rig);
    REQUIRE(zonesAfter != zonesBefore);
    REQUIRE(coversZone(windowOf(rig, 2), zonesAfter));
    settle(rig);
    CHECK_FALSE(coversZone(windowOf(rig, 2), zonesAfter));
    CHECK(rig.floats().avoidMoves() == 1);
    // y la ventana principal cambia de tamaño (PÁNICO queda más a la izquierda): vuelve a vigilarse con las zonas
    // nuevas
    rig.shell->setSize(1024, 768);
    const auto zonesNarrow = zonesOf(rig);
    CHECK(zonesNarrow != zonesAfter);
}

TEST_CASE("ws179b F4: no free place on a tiny screen hides the window, with a persistent visible state",
          "[ws179b][F4][nospace][hide]")
{
    JuceFixture fx;
    ShellRig rig;
    std::vector<std::string> notices;
    rig.floats().onStatus = [&](const juce::String& t, NoticeClass) { notices.push_back(t.toStdString()); };
    const auto zones = zonesOf(rig);
    openFloat(rig, 4, 1300, 200);
    const auto before = rig.engine->state();
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});  // una pantalla donde la ventana no cabe fuera de la barra
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0); // sobre toda la barra, en una pantalla de 140 px de alto
    settle(rig);
    // Se oculta (editor.hide), no se cierra, y no pide el primer plano
    CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Hidden);
    CHECK(rig.floats().contains(PluginId{4}));
    CHECK(rig.floats().isPanicHidden(PluginId{4}));
    CHECK(rig.floats().panicHiddenCount() == 1);
    int hides = 0;
    int closes = 0;
    for (const auto& c : rig.engine->editorCalls())
    {
        hides += c.kind == Kind::Hide ? 1 : 0;
        closes += c.kind == Kind::Close ? 1 : 0;
        CHECK_FALSE(c.focus.bringToFront); // ninguna orden pidió el primer plano
    }
    CHECK(hides == 1);
    CHECK(closes == 0);
    // El plugin sigue en el rack, activo y sin bypass: oculta la ventana, no el procesado
    const auto after = rig.engine->state();
    CHECK(after.channels == before.channels);
    // Estado persistente y visible: aviso fijo junto a PANICO y ojo en rojo
    auto& chip = rig.rack().panicHiddenChip();
    CHECK(chip.isVisible());
    CHECK(chip.text().contains(juce::String::fromUTF8("oculta: tapaba PÁNICO")));
    for (const auto& z : zonesOf(rig)) // el aviso nunca cubre PANICO, SHOW ni los botones de cue (ni su holgura)
        CHECK_FALSE(chip.getBounds().intersects(z));
    CHECK(chip.getHeight() >= (rig.rack().density() == Density::Touch ? 56 : 44)); // objetivo táctil
    REQUIRE_FALSE(notices.empty());
    CHECK(notices.back().find("oculta") != std::string::npos);
    const auto n = notices.size();
    settle(rig); // el estado dura: no se repite el aviso ni la orden
    CHECK(notices.size() == n);
    CHECK(rig.floats().panicHiddenCount() == 1);
    // Con la ventana todavia sin sitio, tocar el ojo no la muestra encima de los controles y lo dice
    CHECK(rig.rack().toggleFloatingEditor(PluginId{4}) == FloatingEditors::ToggleResult::Refused);
    CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Hidden);
    CHECK(notices.back().find("Sigue sin haber sitio") != std::string::npos);
    CHECK(chip.isVisible());
    // Recuperacion desde el ojo cuando hay sitio (pantalla normal): se muestra recolocada, sin primer plano
    rig.floats().setAreasOverride({{0, 0, 1920, 1040}});
    CHECK(rig.rack().toggleFloatingEditor(PluginId{4}) == FloatingEditors::ToggleResult::Opened);
    CHECK_FALSE(rig.floats().isPanicHidden(PluginId{4}));
    CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK_FALSE(coversZone(windowOf(rig, 4), zones));
    CHECK_FALSE(chip.isVisible());
    CHECK(rig.engine->editorCalls().back().kind == Kind::Show);
    CHECK_FALSE(rig.engine->editorCalls().back().focus.bringToFront);
    CHECK(rig.floats().panicHiddenCount() == 0);
}

TEST_CASE("ws179b F4: windows hidden by a layer or by minimising are not touched, and the cap of 8 stays",
          "[ws179b][F4][guards]")
{
    JuceFixture fx;
    ShellRig rig;
    const auto zones = zonesOf(rig);
    openFloat(rig, 4);
    // oculta por una capa: aunque la ventana «esté» sobre la barra, no se envía nada
    rig.shell->openSettings(SettingsSection::Midi);
    rig.tick();
    const int calls = static_cast<int>(rig.engine->editorCalls().size());
    rig.floats().refresh();
    CHECK(static_cast<int>(rig.engine->editorCalls().size()) == calls);
    rig.shell->closeSettings();
    rig.tick();
    // minimizada la app: tampoco
    rig.floats().windowMinimised(true);
    const int minCalls = static_cast<int>(rig.engine->editorCalls().size());
    rig.floats().refresh();
    CHECK(static_cast<int>(rig.engine->editorCalls().size()) == minCalls);
    rig.floats().windowMinimised(false);
    CHECK_FALSE(coversZone(windowOf(rig, 4), zones));
}

TEST_CASE("ws179b F4: the cap of 8 floating windows still holds with the protection on", "[ws179b][F4][cap]")
{
    JuceFixture fx;
    ShellRig rig;
    std::vector<std::string> notices;
    rig.floats().onStatus = [&](const juce::String& t, NoticeClass) { notices.push_back(t.toStdString()); };
    // Plugins de sobra con editor: se añaden al primer canal hasta tener al menos 10
    const auto channel = rig.engine->state().channels.front().id;
    const auto allIds = [&]
    {
        std::vector<PluginId> ids;
        for (const auto& c : rig.engine->state().channels)
            for (const auto& s : c.slots)
                ids.push_back(s.id);
        return ids;
    };
    for (int i = 0; allIds().size() < 10 && i < 20; ++i)
        REQUIRE(rig.engine->addPlugin(channel, "Extra " + std::to_string(i)) == CommandResult::Ok);
    const auto ids = allIds();
    REQUIRE(ids.size() >= 10);
    int opened = 0;
    int refused = 0;
    for (const auto id : ids)
    {
        rig.engine->setHasEditor(id, true);
        rig.engine->setEditorNaturalSize(id, 300, 200, true, false);
        const auto r = rig.floats().open(id, false);
        opened += r == FloatingEditors::OpenResult::Opened ? 1 : 0;
        refused += r == FloatingEditors::OpenResult::Limit ? 1 : 0;
    }
    CHECK(opened == static_cast<int>(kMaxFloatingWindows));
    CHECK(opened == 8);
    CHECK(refused == static_cast<int>(ids.size()) - 8);
    CHECK(rig.floats().count() == 8);
    CHECK_FALSE(notices.empty()); // el aviso del tope
    // Todas las colocaciones enviadas (la cascada de 8) esquivan la barra
    const auto zones = zonesOf(rig);
    int checked = 0;
    for (const auto& c : rig.engine->editorCalls())
        if (c.kind == Kind::Open)
        {
            CHECK_FALSE(coversZone({c.placement.x, c.placement.y, 1, 1}, zones));
            ++checked;
        }
    CHECK(checked == 8);
}

TEST_CASE("ws179b F2: AltGr (Ctrl+Alt+Space) is not the shortcut and the field keeps writing what it should",
          "[ws179b][F2][altgr]")
{
    JuceFixture fx;
    ShellRig rig;
    rig.shell->openPalette();
    rig.tick();
    auto& search = rig.shell->palette().searchBox();
    search.setText({}, false);
    // En Windows AltGr llega como Ctrl+Alt: no es el atajo (que es Ctrl a secas) y el campo escribe el espacio
    const juce::KeyPress altGr(
        juce::KeyPress::spaceKey,
        juce::ModifierKeys(juce::ModifierKeys::commandModifier | juce::ModifierKeys::altModifier), ' ');
    dispatchKey(search, altGr);
    CHECK_FALSE(rig.engine->state().panic.on);
    CHECK(search.getText() == " ");
    // otro campo de la ventana, con el atajo de verdad inmediatamente después
    CHECK(dispatchKey(search, panicKeyWithChar()));
    rig.engine->update(0.1);
    CHECK(rig.engine->state().panic.on);
    CHECK(search.getText() == " "); // el atajo no añadió nada
}

TEST_CASE("ws179b F4: with the engine cap of 2 hidden windows the third is never hidden: it stays over PANIC with its "
          "warning",
          "[ws179b][F4][hide][several][cap2]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        const auto zones = zonesOf(rig);
        openFloat(rig, 4, 1300, 200);
        openFloat(rig, 3, 1300, 200);
        openFloat(rig, 2, 1300, 200);
        rig.floats().setAreasOverride({{0, 0, 1366, 140}}); // sin sitio para ninguna
        int step = 0;
        for (const std::uint32_t id : {4u, 3u, 2u})
        {
            rig.engine->simulateEditorMoved(PluginId{id}, 30 + step++, 0);
            settle(rig);
        }
        // El motor sólo conserva 2 ocultas: ocultar la tercera cerraría otra. Se ocultan 2 y la tercera queda a la
        // vista
        CHECK(rig.floats().panicHiddenCount() == 2);
        CHECK(rig.floats().isPanicOver(PluginId{2}));
        CHECK(rig.engine->pluginDetail(PluginId{2}).editor == EditorStatus::Visible);
        CHECK(rig.floats().panicProblemCount() == 3);
        // El estado visible no depende de que el remedio funcione: 3 ojos en rojo (2 ocultas + 1 sobre), con su ayuda
        const auto lookup = [](const SlotView&) { return EditorKnowledge{true, true, false}; };
        int hiddenEyes = 0;
        int overEyes = 0;
        for (const auto& channel : rig.engine->state().channels)
            for (const auto& eye : eyeSlotsOf(std::span<const SlotView>(channel.slots), &rig.floats().set(), lookup))
            {
                hiddenEyes += eye.status == EyeStatus::PanicHidden ? 1 : 0;
                overEyes += eye.status == EyeStatus::PanicOver ? 1 : 0;
                if (eye.status == EyeStatus::PanicHidden || eye.status == EyeStatus::PanicOver)
                {
                    CHECK(eyeEnabled(eye.status));
                    CHECK(eyeOrderFor(eye.status) == EyeOrder::Recover);
                    CHECK(help::find(eyeHelpId(eye.status)) != nullptr);
                }
            }
        CHECK(hiddenEyes == 2);
        CHECK(overEyes == 1);
        auto& chip = rig.rack().panicHiddenChip();
        REQUIRE(chip.isVisible());
        // distingue cuántas están sobre los controles y cuántas ocultas
        CHECK(chip.text().contains(juce::String::fromUTF8("1 ventana sobre PÁNICO · 2 ocultas")));
        CHECK(help::textFor(&chip).isNotEmpty());
        // Órdenes acotadas: ninguna más por mucho que pase el tiempo; y el motor nunca cerró nada
        const auto orders = rig.engine->editorCalls().size();
        for (int i = 0; i < 60; ++i)
            settle(rig); // 18 s de sondeos
        CHECK(rig.engine->editorCalls().size() == orders);
        for (const auto& c : rig.engine->editorCalls())
            CHECK(c.kind != Kind::Close);
        CHECK(chip.isVisible());
        // Hay sitio otra vez: el aviso las recupera todas (apartando la visible y mostrando las ocultas)
        rig.floats().setAreasOverride({{0, 0, 1920, 1040}});
        chip.onClick();
        rig.engine->update(0.1);
        settle(rig);
        CHECK(rig.floats().panicProblemCount() == 0);
        CHECK_FALSE(chip.isVisible());
        for (const std::uint32_t id : {4u, 3u, 2u})
        {
            CHECK(rig.engine->pluginDetail(PluginId{id}).editor == EditorStatus::Visible);
            CHECK_FALSE(coversZone(windowOf(rig, id), zones));
        }
    }
}

TEST_CASE("ws179b F4: closing, or closing all, a hidden window clears its state and the notice",
          "[ws179b][F4][hide][close]")
{
    JuceFixture fx;
    ShellRig rig;
    openFloat(rig, 4, 1300, 200);
    openFloat(rig, 3, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    settle(rig);
    rig.engine->simulateEditorMoved(PluginId{3}, 31, 0);
    settle(rig);
    REQUIRE(rig.floats().panicHiddenCount() == 2);
    REQUIRE(rig.floats().close(PluginId{4}));
    CHECK(rig.floats().panicHiddenCount() == 1);
    CHECK(rig.rack().panicHiddenChip().isVisible());
    CHECK(rig.floats().closeAll() == 1);
    CHECK(rig.floats().panicHiddenCount() == 0);
    CHECK_FALSE(rig.rack().panicHiddenChip().isVisible());
}

// ---------------------------------------------------------------------------------------------------------------------
// Ronda 4: el estado visible sale del HECHO. Caminos (a)-(f): con cada fallo del remedio, mientras hay solape a la
// vista hay aviso y ojo rojo, y las órdenes enviadas al motor están acotadas.
// ---------------------------------------------------------------------------------------------------------------------

namespace
{
int countOrders(ShellRig& rig, Kind kind)
{
    int n = 0;
    for (const auto& c : rig.engine->editorCalls())
        n += c.kind == kind ? 1 : 0;
    return n;
}

/// Mientras `id` solapa los controles a la vista: aviso fijo con su texto y ojo rojo.
void requireVisibleWarning(ShellRig& rig, std::uint32_t id)
{
    {
        const auto pl = rig.engine->pluginDetail(PluginId{id}).placement;
        INFO("estado " << static_cast<int>(rig.engine->pluginDetail(PluginId{id}).editor) << " caja " << pl.x << ","
                       << pl.y << " " << pl.width << "x" << pl.height << " marco " << pl.frame << " en el conjunto "
                       << rig.floats().contains(PluginId{id}) << " zonas " << rig.floats().currentZones().size()
                       << " primera "
                       << (rig.floats().currentZones().empty() ? juce::String()
                                                               : rig.floats().currentZones().front().toString())
                              .toStdString());
        REQUIRE(rig.floats().isPanicOver(PluginId{id}));
    }
    auto& chip = rig.rack().panicHiddenChip();
    CHECK(chip.isVisible());
    CHECK(chip.text().contains(juce::String::fromUTF8("sobre PÁNICO: muévela")));
    const auto lookup = [](const SlotView&) { return EditorKnowledge{true, true, false}; };
    bool red = false;
    for (const auto& channel : rig.engine->state().channels)
        for (const auto& slot : channel.slots)
            if (slot.id == PluginId{id})
                for (const auto& eye : eyeSlotsOf(std::span<const SlotView>(&slot, 1), &rig.floats().set(), lookup))
                    red = red || eye.status == EyeStatus::PanicOver;
    CHECK(red);
}
} // namespace

TEST_CASE("ws179b F4 (a): the engine rejects editor.hide: warning and red eye stay fixed, hide orders are bounded",
          "[ws179b][F4][hide][paths][reject]")
{
    JuceFixture fx;
    ShellRig rig;
    openFloat(rig, 4, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}}); // sin sitio: se intenta ocultar
    rig.engine->setRejectEditorHide(PluginId{4}, true);
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    requireVisibleWarning(rig, 4); // desde la primera lectura, sin esperar a ningún remedio
    for (int i = 0; i < 100; ++i)  // 30 s de sondeos
    {
        settle(rig);
        requireVisibleWarning(rig, 4); // el aviso nunca se apaga mientras solape y esté a la vista
    }
    CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK_FALSE(rig.floats().isPanicHidden(PluginId{4}));
    // acotado: como mucho 3 `editor.hide` por episodio, espaciados 5 s (no uno por sondeo, que serían ~200)
    CHECK(countOrders(rig, Kind::Hide) <= 3);
    CHECK(countOrders(rig, Kind::Close) == 0);
    // y al volver a tener sitio y tocar el ojo se aparta
    rig.floats().setAreasOverride({{0, 0, 1920, 1040}});
    CHECK(rig.rack().toggleFloatingEditor(PluginId{4}) == FloatingEditors::ToggleResult::Opened);
    CHECK_FALSE(rig.floats().isPanicOver(PluginId{4}));
    CHECK_FALSE(rig.rack().panicHiddenChip().isVisible());
}

TEST_CASE(
    "ws179b F4 (b): hide accepted but the window still visible - the warning stays on and hide orders are bounded",
    "[ws179b][F4][hide][paths][ignorehide]")
{
    JuceFixture fx;
    ShellRig rig;
    openFloat(rig, 4, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});
    rig.engine->setIgnoreEditorHide(PluginId{4}, true);
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    for (int i = 0; i < 100; ++i)
    {
        settle(rig);
        requireVisibleWarning(rig, 4); // ni durante el plazo de espera del hide ni en las fases entre intentos
    }
    CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK(countOrders(rig, Kind::Hide) <= 3);
    CHECK(countOrders(rig, Kind::Close) == 0);
    for (const auto& c : rig.engine->editorCalls())
        CHECK_FALSE(c.focus.bringToFront);
}

TEST_CASE(
    "ws179b F4 (c): if the engine closes a window we thought hidden, the state is cleared and the user is told once",
    "[ws179b][F4][hide][paths][engineclosed]")
{
    JuceFixture fx;
    ShellRig rig;
    std::vector<std::string> notices;
    rig.floats().onStatus = [&](const juce::String& t, NoticeClass) { notices.push_back(t.toStdString()); };
    openFloat(rig, 4, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    settle(rig);
    REQUIRE(rig.floats().isPanicHidden(PluginId{4}));
    notices.clear();
    // El motor cierra la ventana oculta (p. ej. por su tope de ocultas)
    rig.engine->simulateEditorClosedByUser(PluginId{4}, true);
    settle(rig);
    CHECK_FALSE(rig.floats().contains(PluginId{4}));
    CHECK(rig.floats().panicProblemCount() == 0);
    CHECK_FALSE(rig.rack().panicHiddenChip().isVisible());
    int told = 0;
    for (const auto& n : notices)
        told += n.find("cerró la ventana de") != std::string::npos ? 1 : 0;
    CHECK(told == 1);
    settle(rig);
    CHECK(told == 1);
}

TEST_CASE("ws179b F4 (d): with the engine link lost the fact stays on screen and no order is sent per poll",
          "[ws179b][F4][hide][paths][nolink]")
{
    JuceFixture fx;
    ShellRig rig;
    openFloat(rig, 4, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});
    rig.engine->setIgnoreEditorHide(PluginId{4}, true);
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    settle(rig);
    requireVisibleWarning(rig, 4);
    rig.shell->setInputsProvider(
        []
        {
            ShellInputs in;
            in.connection = ConnectionStatus::Lost;
            in.hasState = true;
            return in;
        });
    rig.tick();
    const auto orders = rig.engine->editorCalls().size();
    for (int i = 0; i < 40; ++i)
    {
        settle(rig);
        rig.tick();
        requireVisibleWarning(rig, 4); // la última caja publicada sigue solapando: el aviso sigue
    }
    CHECK(rig.engine->editorCalls().size() <=
          orders + 3); // sólo los reintentos espaciados del hide, nunca uno por sondeo
}

TEST_CASE(
    "ws179b F4 (e): dragging it over the bar again and again: always a warning while over, one move order per episode",
    "[ws179b][F4][hide][paths][repeat]")
{
    JuceFixture fx;
    ShellRig rig;
    const auto zones = zonesOf(rig);
    const auto panic = zones.front();
    openFloat(rig, 4);
    const int baseline = countOrders(rig, Kind::Show);
    for (int i = 0; i < 10; ++i)
    {
        rig.engine->simulateEditorMoved(PluginId{4}, panic.getX() - 200 + i * 5, panic.getY() - 10);
        requireVisibleWarning(rig,
                              4); // en cuanto el motor publica la caja solapada, hay aviso (sin esperar al remedio)
        settle(rig);              // el remedio la aparta una vez
        CHECK_FALSE(rig.floats().isPanicOver(PluginId{4}));
        CHECK_FALSE(rig.rack().panicHiddenChip().isVisible());
    }
    CHECK(countOrders(rig, Kind::Show) - baseline == 10); // exactamente una orden por episodio
    CHECK(countOrders(rig, Kind::Hide) == 0);
    CHECK(countOrders(rig, Kind::Close) == 0);
}

TEST_CASE(
    "ws179b F4 (f): the main window changing size makes a floating window overlap: warning at once, orders bounded",
    "[ws179b][F4][hide][paths][resize]")
{
    JuceFixture fx;
    ShellRig rig;
    const auto before = zonesOf(rig);
    // Una flotante justo debajo de donde estará SHOW/PÁNICO cuando la ventana se estreche, libre ahora
    openFloat(rig, 4, 200, 150);
    rig.engine->simulateEditorMoved(PluginId{4}, 880, 30);
    settle(rig);
    REQUIRE_FALSE(rig.floats().isPanicOver(PluginId{4}));
    rig.shell->setSize(1024, 768);
    const auto after = zonesOf(rig);
    REQUIRE(after != before);
    rig.floats().refresh(); // el motor no ha movido la ventana: ahora es la barra la que se le ha echado encima
    requireVisibleWarning(rig, 4);
    const int orders = static_cast<int>(rig.engine->editorCalls().size());
    for (int i = 0; i < 20; ++i)
        settle(rig);
    CHECK_FALSE(rig.floats().isPanicOver(PluginId{4}));
    CHECK(static_cast<int>(rig.engine->editorCalls().size()) - orders <= 2); // una recolocación, sin bucle
}

TEST_CASE(
    "ws179b F4: recovery that the engine does not show is not closed in silence: it warns and the eye tells the truth",
    "[ws179b][F4][hide][recover][nosilence]")
{
    JuceFixture fx;
    ShellRig rig;
    std::vector<std::string> notices;
    rig.floats().onStatus = [&](const juce::String& t, NoticeClass) { notices.push_back(t.toStdString()); };
    openFloat(rig, 4, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    settle(rig);
    REQUIRE(rig.floats().isPanicHidden(PluginId{4}));
    rig.floats().setAreasOverride({{0, 0, 1920, 1040}});
    rig.engine->setIgnoreEditorPlacement(PluginId{4}, true); // acepta mostrarla y no lo hace
    notices.clear();
    CHECK(rig.rack().toggleFloatingEditor(PluginId{4}) == FloatingEditors::ToggleResult::Opened);
    rig.clockMs += 3500; // pasa el plazo
    rig.floats().refresh();
    CHECK(rig.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Hidden);
    CHECK(rig.floats().contains(PluginId{4}));      // no se cierra en silencio
    CHECK(rig.floats().isPanicHidden(PluginId{4})); // el ojo dice lo que pasa de verdad
    CHECK(rig.rack().panicHiddenChip().isVisible());
    int told = 0;
    for (const auto& n : notices)
        told += n.find("no mostró") != std::string::npos ? 1 : 0;
    CHECK(told == 1);
    CHECK(countOrders(rig, Kind::Close) == 0);
}

TEST_CASE("ws179b F4: the fixed warning never covers PANIC, SHOW, the cues, the cuts counter or the status, Normal and "
          "Touch at 1366",
          "[ws179b][F4][hide][chip][layout]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
        for (const bool over : {true, false})
        {
            ShellRig rig(d, 1366, 900);
            openFloat(rig, 4, 1300, 200);
            rig.floats().setAreasOverride({{0, 0, 1366, 140}});
            if (!over)
                rig.engine->setIgnoreEditorHide(PluginId{4}, false);
            rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
            settle(rig); // oculta (no sobre): el texto cambia y el sitio es el mismo
            auto& chip = rig.rack().panicHiddenChip();
            REQUIRE(chip.isVisible());
            auto& top = rig.rack().topBar();
            const auto inRack = [&](const juce::Rectangle<int>& r) { return r + top.getPosition(); };
            const juce::Rectangle<int> bounds = chip.getBounds();
            CHECK_FALSE(bounds.intersects(inRack(top.panicButton().getBounds())));
            CHECK_FALSE(bounds.intersects(inRack(top.showSwitch().getBounds())));
            CHECK_FALSE(bounds.intersects(inRack(top.prevButton().getBounds())));
            CHECK_FALSE(bounds.intersects(inRack(top.nextButton().getBounds())));
            CHECK_FALSE(bounds.intersects(inRack(top.snapshotBlock().getBounds())));
            CHECK_FALSE(bounds.intersects(inRack(top.statusArea())));
            if (!top.cutsArea().isEmpty())
                CHECK_FALSE(bounds.intersects(inRack(top.cutsArea())));
            CHECK_FALSE(bounds.intersects(inRack(top.cutsCounter().getBounds())));
            for (const auto& z : zonesOf(rig))
                CHECK_FALSE(bounds.intersects(z));
            CHECK(bounds.getHeight() >= (d == Density::Touch ? 56 : 44));
            CHECK(bounds.getWidth() >= (d == Density::Touch ? 56 : 44));
        }
}

TEST_CASE(
    "ws179b F4: three windows over the controls in the SAME pass: the cap of 2 hidden holds and the engine closes none",
    "[ws179b][F4][hide][cap2][samepass]")
{
    JuceFixture fx;
    for (const auto d : kDensities)
    {
        ShellRig rig(d);
        const auto zones = zonesOf(rig);
        openFloat(rig, 4, 1300, 200);
        openFloat(rig, 3, 1300, 200);
        openFloat(rig, 2, 1300, 200);
        rig.floats().setAreasOverride({{0, 0, 1366, 140}}); // sin sitio para ninguna
        // Las tres solapan A LA VEZ: se mueven sin sondeo de por medio y un solo refresco las procesa juntas
        rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
        rig.engine->simulateEditorMoved(PluginId{3}, 31, 0);
        rig.engine->simulateEditorMoved(PluginId{2}, 32, 0);
        rig.floats().refresh();
        rig.clockMs += 300;
        const int hidesBefore = countOrders(rig, Kind::Hide);
        rig.floats().refresh(); // una sola pasada de enforceProtected con las tres a punto
        CHECK(countOrders(rig, Kind::Hide) - hidesBefore == 2); // como mucho las que caben en el tope
        CHECK(rig.floats().panicHiddenCount() == 2);
        int visible = 0;
        for (const std::uint32_t id : {4u, 3u, 2u})
        {
            const auto status = rig.engine->pluginDetail(PluginId{id}).editor;
            visible += status == EditorStatus::Visible ? 1 : 0;
            CHECK(status != EditorStatus::Closed);
            CHECK(rig.floats().contains(PluginId{id})); // el motor no cerró ninguna
        }
        CHECK(visible == 1);
        CHECK(countOrders(rig, Kind::Close) == 0);
        // la que no cupo queda con su aviso
        int over = 0;
        for (const std::uint32_t id : {4u, 3u, 2u})
            over += rig.floats().isPanicOver(PluginId{id}) ? 1 : 0;
        CHECK(over == 1);
        CHECK(rig.rack().panicHiddenChip().isVisible());
        CHECK(
            rig.rack().panicHiddenChip().text().contains(juce::String::fromUTF8("1 ventana sobre PÁNICO · 2 ocultas")));
        // y el motor sigue sin cerrar nada con el paso del tiempo
        for (int i = 0; i < 40; ++i)
            settle(rig);
        CHECK(countOrders(rig, Kind::Close) == 0);
        for (const std::uint32_t id : {4u, 3u, 2u})
            CHECK(rig.floats().contains(PluginId{id}));
        (void)zones;
    }
}

TEST_CASE("ws179b F4: with several windows the warning says how many are over the controls and how many are hidden",
          "[ws179b][F4][hide][text]")
{
    JuceFixture fx;
    ShellRig rig;
    openFloat(rig, 4, 1300, 200);
    openFloat(rig, 3, 1300, 200);
    openFloat(rig, 2, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});
    rig.engine->setRejectEditorHide(PluginId{3}, true); // dos se quedan a la vista: el motor rechaza ocultarlas
    rig.engine->setRejectEditorHide(PluginId{2}, true);
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    rig.engine->simulateEditorMoved(PluginId{3}, 31, 0);
    rig.engine->simulateEditorMoved(PluginId{2}, 32, 0);
    settle(rig);
    auto& chip = rig.rack().panicHiddenChip();
    REQUIRE(chip.isVisible());
    CHECK(chip.text().contains(juce::String::fromUTF8("2 ventanas sobre PÁNICO · 1 oculta")));
}

TEST_CASE("ws179b F4: a visible window whose box is not published or not valid cannot be judged: no warning, no "
          "orders, no crash",
          "[ws179b][F4][hide][invalidbox]")
{
    JuceFixture fx;
    ShellRig rig;
    openFloat(rig, 4, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    rig.engine->simulateEditorResized(PluginId{4}, 0, 0); // el motor deja de publicar tamaño (natural pendiente)
    const int orders = static_cast<int>(rig.engine->editorCalls().size());
    for (int i = 0; i < 20; ++i)
        settle(rig);
    // Límite documentado: sin caja válida no se puede derivar el solape
    CHECK_FALSE(rig.floats().isPanicOver(PluginId{4}));
    CHECK_FALSE(rig.rack().panicHiddenChip().isVisible());
    CHECK(static_cast<int>(rig.engine->editorCalls().size()) == orders);
    // en cuanto el motor publica una caja válida, el hecho se deriva y el aviso sale
    rig.engine->simulateEditorResized(PluginId{4}, 1300, 200);
    requireVisibleWarning(rig, 4);
}

TEST_CASE("ws179b F4: the warning is always visible, never covers a live control or the show name, and is touchable, "
          "at every width",
          "[ws179b][F4][hide][chip][sweep]")
{
    JuceFixture fx;
    int checked = 0;
    for (const auto d : kDensities)
        for (const bool showMode : {false, true})
            for (const int width : {760, 800, 900, 1024, 1100, 1280, 1366, 1600, 1920})
            {
                ShellRig rig(d, width, 900);
                rig.setShow(showMode);
                openFloat(rig, 4, 300, 200);
                const auto zones = zonesOf(rig);
                REQUIRE_FALSE(zones.empty());
                rig.engine->simulateEditorMoved(PluginId{4}, zones.front().getX() - 10, 0); // sobre los controles
                INFO((d == Density::Touch ? "tactil " : "normal ") << (showMode ? "con SHOW " : "") << width << " px");
                REQUIRE(rig.floats().isPanicOver(PluginId{4}));
                auto& chip = rig.rack().panicHiddenChip();
                REQUIRE(chip.isVisible());
                auto& top = rig.rack().topBar();
                const auto bounds = chip.getBounds();
                const auto inRack = [&](const juce::Rectangle<int>& r) { return r + top.getPosition(); };
                CHECK_FALSE(bounds.intersects(inRack(top.panicButton().getBounds())));
                CHECK_FALSE(bounds.intersects(inRack(top.showSwitch().getBounds())));
                CHECK_FALSE(bounds.intersects(inRack(top.prevButton().getBounds())));
                CHECK_FALSE(bounds.intersects(inRack(top.nextButton().getBounds())));
                CHECK_FALSE(bounds.intersects(inRack(top.snapshotBlock().getBounds())));
                CHECK_FALSE(bounds.intersects(inRack(top.statusArea())));
                CHECK_FALSE(bounds.intersects(inRack(top.cutsCounter().getBounds())));
                if (!top.cutsArea().isEmpty())
                    CHECK_FALSE(bounds.intersects(inRack(top.cutsArea())));
                for (const auto& z : zones)
                    CHECK_FALSE(bounds.intersects(z));
                // el nombre del show y la insignia SHOW siguen a la vista
                if (!top.titleGeometry().name.isEmpty())
                    CHECK_FALSE(bounds.intersects(inRack(top.titleGeometry().name)));
                if (!top.titleGeometry().badge.isEmpty())
                    CHECK_FALSE(bounds.intersects(inRack(top.titleGeometry().badge)));
                // zona de toque y dentro de la ventana
                const int touch = d == Density::Touch ? 56 : 44;
                CHECK(bounds.getHeight() >= touch);
                CHECK(bounds.getWidth() >= touch);
                CHECK(rig.rack().getLocalBounds().contains(bounds));
                CHECK(rig.rack().getComponentAt(bounds.getCentre()) ==
                      &chip); // a la vista de verdad (orden Z) y recibe el toque
                ++checked;
            }
    CHECK(checked == 2 * 2 * 9);
}

TEST_CASE(
    "ws179b F4: with the engine publishing Hidden later, pending hides count toward the cap of 2 in the same pass",
    "[ws179b][F4][hide][cap2][pending]")
{
    JuceFixture fx;
    ShellRig rig;
    openFloat(rig, 4, 1300, 200);
    openFloat(rig, 3, 1300, 200);
    openFloat(rig, 2, 1300, 200);
    rig.floats().setAreasOverride({{0, 0, 1366, 140}});
    rig.engine->setDeferEditorHide(true); // el motor real responde de forma asíncrona: `Hidden` llega después
    rig.engine->simulateEditorMoved(PluginId{4}, 30, 0);
    rig.engine->simulateEditorMoved(PluginId{3}, 31, 0);
    rig.engine->simulateEditorMoved(PluginId{2}, 32, 0);
    rig.floats().refresh();
    rig.clockMs += 300;
    const int before = countOrders(rig, Kind::Hide);
    rig.floats().refresh();
    // Todavía no hay ninguna `Hidden` publicada, pero las órdenes pendientes cuentan: sólo 2 `hide` en la pasada
    for (const std::uint32_t id : {4u, 3u, 2u})
        CHECK(rig.engine->pluginDetail(PluginId{id}).editor == EditorStatus::Visible);
    CHECK(countOrders(rig, Kind::Hide) - before == 2);
    // Llegan las dos publicaciones: el motor no cierra nada y la tercera sigue a la vista con su aviso
    rig.engine->completeDeferredEditorHides();
    for (int i = 0; i < 20; ++i)
        settle(rig);
    CHECK(countOrders(rig, Kind::Hide) - before == 2);
    CHECK(countOrders(rig, Kind::Close) == 0);
    CHECK(rig.floats().panicHiddenCount() == 2);
    int visible = 0;
    for (const std::uint32_t id : {4u, 3u, 2u})
    {
        CHECK(rig.floats().contains(PluginId{id}));
        visible += rig.engine->pluginDetail(PluginId{id}).editor == EditorStatus::Visible ? 1 : 0;
    }
    CHECK(visible == 1);
    CHECK(rig.rack().panicHiddenChip().text().contains(juce::String::fromUTF8("1 ventana sobre PÁNICO · 2 ocultas")));
}

TEST_CASE("ws179b F4: the strip warning stays above every mode view, panel and Rack layer, and the live controls keep "
          "receiving touches",
          "[ws179b][F4][hide][chip][zorder]")
{
    JuceFixture fx;
    int checked = 0;
    for (const auto d : kDensities)
        for (const bool showMode : {false, true})
        {
            ShellRig rig(d, 800, 900); // estrecho: el título no tiene sitio y el aviso va en la franja
            rig.setShow(showMode);
            openFloat(rig, 4, 300, 200);
            const auto zones = zonesOf(rig);
            rig.engine->simulateEditorMoved(PluginId{4}, zones.front().getX() - 10, 0);
            auto& chip = rig.rack().panicHiddenChip();
            REQUIRE(chip.isVisible());
            auto& top = rig.rack().topBar();
            const auto inRack = [&](const juce::Component& c)
            { return (c.getBounds() + top.getPosition()).getCentre(); };
            const auto check = [&](const juce::String& where)
            {
                INFO((d == Density::Touch ? "tactil " : "normal ")
                     << (showMode ? "con SHOW " : "") << where.toStdString());
                REQUIRE(chip.isVisible());
                CHECK(rig.rack().getComponentAt(chip.getBounds().getCentre()) == &chip);
                // y PANICO, SHOW y los cues siguen recibiendo el toque (el aviso no los cubre)
                for (juce::Component* control : std::initializer_list<juce::Component*>{
                         &top.panicButton(), &top.showSwitch(), &top.prevButton(), &top.nextButton()})
                {
                    auto* hit = rig.rack().getComponentAt(inRack(*control));
                    CHECK((hit == control || control->isParentOf(hit)));
                }
                ++checked;
            };
            check("rack");
            for (const auto mode : {Mode::Chain, Mode::Cues, Mode::Channels, Mode::Mapping, Mode::Rack})
            {
                rig.rack().showMode(mode);
                rig.tick();
                check("modo " + juce::String(static_cast<int>(mode)));
            }
            if (rig.rack().topBar().cutsVisible())
            {
                rig.rack().topBar().cutsCounter().onClick();
                check("panel de cortes");
                rig.rack().closeCutsPanel();
            }
            rig.rack().showPlugins(true);
            if (rig.rack().pluginsView() != nullptr)
                check("biblioteca");
            rig.rack().showPlugins(false);
            const auto first = firstPlugin(*rig.engine);
            rig.rack().showPluginScreen(true, first);
            if (rig.rack().pluginScreenVisible())
                check("pantalla de plugin");
            rig.rack().showPluginScreen(false);
        }
    CHECK(checked >= 4 * 8);
}
