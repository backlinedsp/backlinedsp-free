// WS-353 (parte c, pieza de core/ui): el contenedor de capas aportadas por extensiones (`ExtensionLayerHost`) y
// `ExtensionContext::goToChannel`. Una extensión FALSA (core/ui no sabe qué función es) aporta capas en cada estado:
// abrir y cerrar (botón y Esc), una sola capa a la vez y convivencia con Ajustes, `Locked` con y sin
// `readOnlyWhenLocked`, SHOW con `readOnlyInShow` verdadero y falso, capa inexistente, extensión que no aporta capas,
// vista que no se puede crear, el flujo de la fuente (`handleChange`, `tick`, `requestLayout`) y la navegación a un
// canal. Sin extensiones la ventana no cambia. Todo offscreen: nada abre ventanas de escritorio ni dispositivos ni
// simula entrada del sistema. Nombres de TEST_CASE sólo ASCII; etiqueta [ws353c-layer].

#include "ExtTestSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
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

/// La vista retirada se destruye en el siguiente ciclo del hilo de mensajes: aquí se deja correr.
void pump()
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
}

/// Cuerpo de prueba: anota lo que le pasa el contenedor.
class StubView final : public ext::ExtensionView
{
public:
    explicit StubView(std::shared_ptr<int> alive, std::shared_ptr<std::vector<bool>> events = nullptr)
        : alive_(std::move(alive)), events_(std::move(events))
    {
        ++*alive_;
    }
    ~StubView() override
    {
        --*alive_;
    }
    int layoutFor(int width) override
    {
        widths.push_back(width);
        return 900; // más alto que la ventana: el Viewport desplaza
    }
    void shownChanged(bool shown) override
    {
        shownLog.push_back(shown);
        if (events_)
            events_->push_back(shown);
    }
    /// Lo que hace un botón de la vista: llama a la shell y SIGUE usando sus miembros al volver (si la vista se hubiera
    /// destruido dentro de la llamada, esto sería un uso tras destruir).
    void press()
    {
        if (action)
            action();
        ++afterAction;
        shownLog.push_back(shownLog.empty() ? false : shownLog.back());
        widths.push_back(afterAction);
    }
    std::function<void()> action;
    int afterAction = 0;
    void handleChange(const RackChange&) override
    {
        ++changes;
    }
    void tick(std::int64_t nowMs) override
    {
        ticks.push_back(nowMs);
    }
    std::vector<int> widths;
    std::vector<bool> shownLog;
    int changes = 0;
    std::vector<std::int64_t> ticks;

private:
    std::shared_ptr<int> alive_;
    std::shared_ptr<std::vector<bool>> events_;
};

class LayerExtension final : public ext::UiExtension
{
public:
    explicit LayerExtension(std::string extensionId = "test.layers") : id_(std::move(extensionId))
    {
    }
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return id_;
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return state;
    }
    [[nodiscard]] ext::LockInfo lockInfo() const override
    {
        ext::LockInfo lock;
        lock.title = "Función de prueba";
        lock.reason = "Esta instalación no tiene licencia.";
        lock.actionLabel = "Cargar";
        lock.actionId = "test.load";
        return lock;
    }
    void runAction(std::string_view actionId, ext::ExtensionContext& context) override
    {
        actions.emplace_back(actionId);
        if (onAction)
            onAction(actionId, context);
    }
    void handleChange(const RackChange&) override
    {
        ++seen;
    }
    std::vector<ext::LayerContribution> layers() override
    {
        if (!contribute)
            return {};
        const auto make = [this](std::string layerId, bool readOnlyInShow, bool readOnlyWhenLocked)
        {
            ext::LayerContribution layer;
            layer.id = std::move(layerId);
            layer.title = "Capa " + layer.id;
            layer.helpId = "test.layer.help";
            layer.readOnlyInShow = readOnlyInShow;
            layer.readOnlyWhenLocked = readOnlyWhenLocked;
            layer.create = [this](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView>
            {
                auto view = std::make_unique<StubView>(alive, shownEvents);
                if (onCreate)
                    onCreate(*view);
                last = view.get();
                return view;
            };
            return layer;
        };
        std::vector<ext::LayerContribution> out{make("one", true, false), make("two", true, false),
                                                make("edit", false, false), make("ro-locked", true, true)};
        ext::LayerContribution broken;
        broken.id = "broken";
        broken.title = "Rota";
        broken.create = [](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView> { return nullptr; };
        out.push_back(std::move(broken));
        ext::LayerContribution none;
        none.id = "no-create";
        none.title = "Sin vista";
        out.push_back(std::move(none));
        return out;
    }
    ext::Availability state = ext::Availability::Available;
    bool contribute = true;
    std::shared_ptr<int> alive = std::make_shared<int>(0);
    std::shared_ptr<std::vector<bool>> shownEvents = std::make_shared<std::vector<bool>>();
    std::function<void(StubView&)> onCreate;
    std::function<void(std::string_view, ext::ExtensionContext&)> onAction;
    StubView* last = nullptr;
    std::vector<std::string> actions;
    int seen = 0;

private:
    std::string id_;
};

struct ShellRig
{
    explicit ShellRig(ext::UiExtensions extensions = {}, Density density = Density::Normal)
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        o.extensions = std::move(extensions);
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 800);
        shell->setTextFocusProbe([] { return false; });
        shell->setVisible(true);
        tick();
    }
    void tick(juce::uint32 step = 100)
    {
        now += step;
        shell->refresh(now);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

std::shared_ptr<LayerExtension> makeExt()
{
    return std::make_shared<LayerExtension>();
}
} // namespace

TEST_CASE("ws353c layer: opening and closing a contributed layer", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    CHECK_FALSE(shell.layerOpen());
    CHECK_FALSE(shell.layerHost().isVisible());

    shell.openLayer("one");
    REQUIRE(shell.layerOpen());
    CHECK(shell.layerHost().isVisible());
    CHECK(shell.layerHost().layerId() == "one");
    CHECK(shell.layerHost().title() == "Capa one");
    pump();
    CHECK(*extension->alive == 1);
    REQUIRE(extension->last != nullptr);
    CHECK(extension->last->shownLog == std::vector<bool>{true}); // se puso a la vista
    CHECK_FALSE(extension->last->widths.empty());                // y se repartió con el ancho del cuerpo
    // Bajo la barra superior, ocupando el resto de la ventana (como Ajustes).
    CHECK(shell.layerHost().getBounds() == shell.settings().getBounds());
    CHECK(shell.layerHost().getY() > 0);
    CHECK(shell.layerHost().getWidth() == shell.getWidth());
    CHECK(shell.layerHost().getBottom() == shell.getHeight());
    // El cuerpo es el de la vista: más alto que el hueco, dentro del Viewport.
    CHECK(extension->last->getHeight() >= 900);

    auto* view = extension->last;
    shell.closeLayer();
    CHECK_FALSE(shell.layerOpen());
    CHECK_FALSE(shell.layerHost().isVisible());
    pump();
    CHECK(*extension->alive == 0); // la vista se destruyó
    (void)view;
    shell.closeLayer(); // idempotente
    CHECK_FALSE(shell.layerOpen());

    // Abrir la que ya está abierta no la recrea.
    shell.openLayer("one");
    auto* first = extension->last;
    shell.openLayer("one");
    CHECK(extension->last == first);
    pump();
    CHECK(*extension->alive == 1);
}

TEST_CASE("ws353c layer: the Close button and Escape close it", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    shell.openLayer("one");
    REQUIRE(shell.layerOpen());
    CHECK(shell.layerHost().closeButton().isVisible());
    CHECK(shell.layerHost().closeButton().text() == "Cerrar");
    CHECK(shell.layerHost().closeButton().getHeight() >= shell.layerHost().metrics().ctl);
    shell.layerHost().closeButton().onClick();
    CHECK_FALSE(shell.layerOpen());

    shell.openLayer("one");
    REQUIRE(shell.layerOpen());
    CHECK(shell.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // por la shell
    CHECK_FALSE(shell.layerOpen());

    shell.openLayer("two");
    REQUIRE(shell.layerOpen());
    CHECK(shell.layerHost().keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // por el propio contenedor
    CHECK_FALSE(shell.layerOpen());
    shell.openLayer("two");
    CHECK_FALSE(shell.layerHost().keyPressed(juce::KeyPress('a'))); // otras teclas no son suyas
    CHECK(shell.layerOpen());
}

TEST_CASE("ws353c layer: one layer at a time and it lives together with Settings like another layer", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    shell.openLayer("one");
    shell.openLayer("two");
    CHECK(shell.layerHost().layerId() == "two");
    pump();
    CHECK(*extension->alive == 1); // la anterior se destruyó

    shell.openSettings(); // abrir Ajustes cierra la capa
    CHECK(shell.settingsVisible());
    CHECK_FALSE(shell.layerOpen());
    shell.openLayer("one"); // y abrir una capa cierra Ajustes
    CHECK_FALSE(shell.settingsVisible());
    CHECK(shell.layerOpen());
    shell.openLayer("two");
    CHECK(shell.layerOpen());
}

TEST_CASE("ws353c layer: unknown, broken and view-less layers do nothing", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    for (const char* id : {"nope", "", "broken", "no-create"})
    {
        shell.openLayer(id);
        CHECK_FALSE(shell.layerOpen());
        CHECK_FALSE(shell.layerHost().isVisible());
    }
    shell.openLayer("one");
    shell.openLayer("nope"); // una desconocida no cierra la abierta
    CHECK(shell.layerHost().layerId() == "one");
    shell.openLayer("broken"); // una vista que no se crea: la anterior ya se cerró y no queda nada a medias
    CHECK_FALSE(shell.layerOpen());
    CHECK_FALSE(shell.layerHost().isVisible());
    pump();
    CHECK(*extension->alive == 0);
}

TEST_CASE("ws353c layer: an extension without layers, a hidden one, and no extensions at all", "[ws353c-layer]")
{
    JuceFixture juce;
    {
        auto extension = makeExt();
        extension->contribute = false;
        ShellRig rig({extension});
        rig.shell->openLayer("one");
        CHECK_FALSE(rig.shell->layerOpen());
    }
    {
        auto extension = makeExt();
        extension->state = ext::Availability::Hidden;
        ShellRig rig({extension});
        rig.shell->openLayer("one");
        CHECK_FALSE(rig.shell->layerOpen());
        pump();
        CHECK(*extension->alive == 0);
    }
    {
        // Sin extensiones (la edición Free) la ventana es la de siempre: la capa no existe ni se ve ni toca nada.
        ShellRig plain;
        ShellRig withExt({makeExt()});
        auto& shell = *plain.shell;
        const auto rackBounds = shell.rack().getBounds();
        const auto settingsBounds = shell.settings().getBounds();
        shell.openLayer("one");
        shell.goToChannel("ch1"); // sin extensiones también es un contexto válido: lleva al canal
        shell.closeLayer();
        CHECK_FALSE(shell.layerOpen());
        CHECK_FALSE(shell.layerHost().isVisible());
        CHECK(shell.rack().getBounds() == rackBounds);
        CHECK(shell.settings().getBounds() == settingsBounds);
        CHECK_FALSE(shell.settingsVisible());
        // La paleta y los menús no ganan nada (las capas no añaden entradas por sí solas).
        CHECK(plain.shell->menuModel().provider().size() == withExt.shell->menuModel().provider().size());
        CHECK(plain.shell->menuModel().provider().size() == 4);
    }
}

TEST_CASE("ws353c layer: locked shows the lock card unless it is read only when locked", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    extension->state = ext::Availability::Locked;
    ShellRig rig({extension});
    auto& shell = *rig.shell;

    shell.openLayer("one"); // sin readOnlyWhenLocked: la tarjeta, no la vista
    REQUIRE(shell.layerOpen());
    CHECK(shell.layerHost().showsLockCard());
    CHECK(shell.layerHost().view() == nullptr);
    pump();
    CHECK(*extension->alive == 0); // la vista ni se crea
    CHECK(shell.layerHost().lockButton().isVisible());
    CHECK(shell.layerHost().lockButton().text() == "Cargar");
    CHECK(shell.layerHost().lockInfo().title == "Función de prueba");
    shell.layerHost().lockButton().onClick(); // el botón de la tarjeta llega a la extensión dueña
    CHECK(extension->actions == std::vector<std::string>{"test.load"});
    CHECK(shell.layerHost().closeButton().isVisible()); // y se cierra como cualquier capa
    shell.closeLayer();

    shell.openLayer("ro-locked"); // con readOnlyWhenLocked: la vista se crea igual
    REQUIRE(shell.layerOpen());
    CHECK_FALSE(shell.layerHost().showsLockCard());
    CHECK(shell.layerHost().view() != nullptr);
    pump();
    CHECK(*extension->alive == 1);
    shell.closeLayer();

    // La disponibilidad cambia con la capa abierta: de Available a Locked y de vuelta.
    extension->state = ext::Availability::Available;
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok); // el registro se entera del cambio de disponibilidad
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.tick();
    shell.openLayer("one");
    REQUIRE(shell.layerHost().view() != nullptr);
    extension->state = ext::Availability::Locked;
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok); // un cambio de la fuente: el registro compara
    rig.tick();
    CHECK(shell.layerHost().showsLockCard());
    CHECK(shell.layerHost().view() == nullptr);
    pump();
    CHECK(*extension->alive == 0);
    extension->state = ext::Availability::Available;
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.tick();
    CHECK_FALSE(shell.layerHost().showsLockCard());
    CHECK(shell.layerHost().view() != nullptr);
    // La extensión pasa a oculta con la capa abierta: se cierra.
    extension->state = ext::Availability::Hidden;
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    // (Hidden en caliente se trata como Locked: el contrato del registro) la capa sigue con su tarjeta.
    CHECK(shell.layerOpen());
}

TEST_CASE("ws353c layer: SHOW opens read-only layers and refuses the ones that edit", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    shell.openLayer("edit"); // readOnlyInShow falso: no se abre
    CHECK_FALSE(shell.layerOpen());
    shell.openLayer("one"); // readOnlyInShow verdadero: se abre igual
    CHECK(shell.layerOpen());
    // Con la capa abierta se pone y se quita SHOW: la capa sigue (lo que cambia lo decide la vista).
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.tick();
    CHECK(shell.layerOpen());
    shell.openLayer("edit");
    CHECK(shell.layerHost().layerId() == "edit"); // fuera de SHOW sí
}

TEST_CASE("ws353c layer: the view follows the source, the clock, the width and the style", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    shell.openLayer("one");
    auto* view = extension->last;
    REQUIRE(view != nullptr);
    const int seen = view->changes;
    rig.engine->setSessionInfo(true, "", false); // un cambio de la fuente llega a la vista abierta
    CHECK(view->changes > seen);
    const int closedSeen = extension->seen;
    // Cerrada, ya no recibe nada.
    shell.closeLayer();
    rig.engine->setSessionInfo(false, "", false);
    CHECK(extension->seen > closedSeen); // la extensión sí (siempre)

    shell.openLayer("one");
    view = extension->last;
    const auto firstTicks = view->ticks.size();
    rig.tick(300);
    rig.tick(300);                               // < 1 s
    CHECK(view->ticks.size() == firstTicks + 1); // la primera vez entra; después, una por segundo
    rig.tick(1200);
    CHECK(view->ticks.size() == firstTicks + 2);

    // `requestLayout` vuelve a repartir con el ancho del cuerpo (sin barra de desplazamiento).
    const auto layouts = view->widths.size();
    view->relayout();
    CHECK(view->widths.size() == layouts + 1);
    // Cambiar el tamaño de la ventana la reparte de nuevo con otro ancho.
    const int before = view->widths.back();
    shell.setSize(1000, 700);
    CHECK(view->widths.back() < before);
    // Otra densidad: el contenedor y la vista cambian de estilo.
    shell.applyAppearance({Density::Touch, ThemeMode::Dark, TextScale::Normal, true, false, false});
    CHECK(shell.layerHost().density() == Density::Touch);
    CHECK(view->density() == Density::Touch);
    CHECK(shell.layerHost().closeButton().getHeight() >= 56);
}

TEST_CASE("ws353c layer: palette and menu entries of an extension open its layer", "[ws353c-layer]")
{
    JuceFixture juce;
    class Opener final : public ext::UiExtension
    {
    public:
        std::string_view id() const noexcept override
        {
            return "test.opener";
        }
        ext::Availability availability() const noexcept override
        {
            return ext::Availability::Available;
        }
        std::vector<ext::LayerContribution> layers() override
        {
            ext::LayerContribution layer;
            layer.id = "opener.layer";
            layer.title = "Abierta";
            layer.create = [](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView>
            { return std::make_unique<StubView>(std::make_shared<int>(0)); };
            return {std::move(layer)};
        }
        std::vector<ext::PaletteContribution> paletteCommands() override
        {
            ext::PaletteContribution c;
            c.id = "opener.palette";
            c.title = "Abrir capa";
            c.run = [](ext::ExtensionContext& ctx) { ctx.openLayer("opener.layer"); };
            return {std::move(c)};
        }
        std::vector<ext::MenuContribution> menuEntries() override
        {
            ext::MenuContribution c;
            c.id = "opener.menu";
            c.title = "Abrir capa…";
            c.run = [](ext::ExtensionContext& ctx) { ctx.openLayer("opener.layer"); };
            return {std::move(c)};
        }
    };
    ShellRig rig({std::make_shared<Opener>()});
    auto& shell = *rig.shell;
    REQUIRE(shell.rack().extensions().runPaletteCommand("opener.palette", shell));
    CHECK(shell.layerOpen());
    shell.closeLayer();
    REQUIRE(shell.rack().extensions().runMenuEntry("opener.menu", shell));
    CHECK(shell.layerOpen());
}

TEST_CASE("ws353c layer: goToChannel opens the channel screen, closes the layer, and ignores bad ids", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    REQUIRE_FALSE(rig.engine->state().channels.empty());
    const auto id = rig.engine->state().channels.front().id;
    const std::string text = "ch" + std::to_string(id.value);
    REQUIRE(parseChannelId(text).has_value());

    shell.openLayer("one");
    REQUIRE(shell.layerOpen());
    // Ids que no llevan a ninguna parte: ni cierran la capa ni rompen nada.
    for (const char* bad : {"", "ch", "zzz", "ch99999", "ch-1", "  "})
    {
        shell.goToChannel(bad);
        CHECK(shell.layerOpen());
        CHECK(shell.rack().pluginScreen() == nullptr);
    }
    shell.goToChannel(text);
    CHECK_FALSE(shell.layerOpen()); // como Ajustes al navegar: la capa se cierra
    CHECK(shell.rack().pluginScreen() != nullptr);

    // Con Ajustes abierto también se cierra.
    ShellRig other({extension});
    other.shell->openSettings();
    REQUIRE(other.shell->settingsVisible());
    other.shell->goToChannel(text);
    CHECK_FALSE(other.shell->settingsVisible());
    CHECK(other.shell->rack().pluginScreen() != nullptr);

    // Un contexto sin shell (el de pruebas, el del Rack suelto) lo ignora.
    ShellRig bare;
    testing::NullExtensionContext context(bare.engine.get());
    context.goToChannel(text);
    context.goToChannel("");
    CHECK(bare.shell->rack().pluginScreen() == nullptr);
}

TEST_CASE("ws353c layer: a view button can close the layer, open another or go to a channel and keep using itself",
          "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    const std::string channel = "ch" + std::to_string(rig.engine->state().channels.front().id.value);

    const auto scenario = [&](const char* name, const std::function<void(StubView&)>& action, bool opensTwo)
    {
        INFO(name);
        shell.openLayer("one");
        REQUIRE(shell.layerOpen());
        auto* view = extension->last;
        REQUIRE(view != nullptr);
        view->action = [&] { action(*view); };
        const auto alive = *extension->alive;
        view->press(); // el botón llama a la shell y después sigue tocando sus miembros
        CHECK(view->afterAction == 1);
        CHECK(shell.layerOpen() == opensTwo); // el estado de la shell ya es el nuevo, al instante
        CHECK(shell.layerHost().pendingDestructions() == 1);
        CHECK(*extension->alive >= alive); // la vieja sigue viva hasta el siguiente ciclo
        pump();
        CHECK(shell.layerHost().pendingDestructions() == 0);
        shell.closeLayer();
        pump();
        CHECK(*extension->alive == 0);
    };
    scenario("go to channel", [&](StubView&) { shell.goToChannel(channel); }, false);
    scenario("close", [&](StubView&) { shell.closeLayer(); }, false);
    scenario("open another layer", [&](StubView&) { shell.openLayer("two"); }, true);
    CHECK(shell.layerHost().layerId().empty());

    // Reabrir la misma capa antes de la destrucción diferida: una vista nueva, y la vieja se va después.
    shell.openLayer("one");
    shell.closeLayer();
    CHECK_FALSE(shell.layerOpen());
    CHECK(shell.layerHost().pendingDestructions() == 1);
    shell.openLayer("one");
    CHECK(shell.layerOpen());
    CHECK(*extension->alive == 2);
    pump();
    CHECK(*extension->alive == 1);
    CHECK(shell.layerHost().view() != nullptr);

    // «Cerrar» y la acción de la tarjeta de bloqueo desde su propio callback.
    shell.closeLayer();
    pump();
    shell.openLayer("one");
    shell.layerHost().closeButton().onClick();
    CHECK_FALSE(shell.layerOpen());
    extension->state = ext::Availability::Locked;
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.tick();
    shell.openLayer("one");
    REQUIRE(shell.layerHost().showsLockCard());
    extension->onAction = [&](std::string_view, ext::ExtensionContext&) { shell.closeLayer(); };
    shell.layerHost().lockButton().onClick(); // la acción cierra la capa dentro del propio clic
    CHECK_FALSE(shell.layerOpen());
}

TEST_CASE("ws353c layer: destroying the shell with a pending destruction or an open layer is safe", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    {
        ShellRig rig({extension});
        rig.shell->openLayer("one");
        rig.shell->closeLayer(); // destrucción pendiente
        CHECK(rig.shell->layerHost().pendingDestructions() == 1);
    }
    pump(); // el diferido de un contenedor que ya no existe no hace nada
    CHECK(*extension->alive == 0);
    extension->shownEvents->clear();
    {
        ShellRig rig({extension});
        rig.shell->openLayer("one");
        CHECK(*extension->shownEvents == std::vector<bool>{true});
    }
    // La vista mostrada recibe `shownChanged(false)` aunque la shell se destruya con la capa abierta.
    CHECK(*extension->shownEvents == std::vector<bool>{true, false});
    pump();
    CHECK(*extension->alive == 0);
}

TEST_CASE("ws353c layer: an edit layer open when SHOW starts is closed with the reason, a read-only one stays",
          "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    shell.openLayer("edit");
    REQUIRE(shell.layerOpen());
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    CHECK_FALSE(shell.layerOpen());
    CHECK(shell.rack().reasonLine().text() == "No está disponible con SHOW puesto.");
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);
    rig.tick();
    shell.openLayer("one");
    REQUIRE(shell.layerOpen());
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    CHECK(shell.layerOpen()); // con readOnlyInShow verdadero sigue abierta
    // Al intentar abrir la de edición con SHOW, el mismo motivo y la abierta no se toca.
    shell.openLayer("edit");
    CHECK(shell.layerHost().layerId() == "one");
    CHECK(shell.rack().reasonLine().text() == "No está disponible con SHOW puesto.");
}

TEST_CASE("ws353c layer: a layer that does not open leaves Settings and the palette as they were", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    shell.openSettings();
    REQUIRE(shell.settingsVisible());
    shell.openLayer("nope");
    CHECK(shell.settingsVisible());
    shell.openLayer("broken");
    CHECK(shell.settingsVisible());
    shell.closeSettings();
    shell.openPalette();
    REQUIRE(shell.paletteVisible());
    shell.openLayer("nope");
    CHECK_FALSE(shell.layerOpen());
    CHECK(shell.paletteVisible()); // la paleta sigue abierta: no se abrió nada
    shell.openLayer("broken");
    CHECK(shell.paletteVisible());
    shell.openLayer("one"); // y al abrir una capa de verdad, la paleta se cierra
    CHECK(shell.layerOpen());
    CHECK_FALSE(shell.paletteVisible());
    shell.closeLayer();
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    shell.openSettings();
    shell.openLayer("edit"); // bloqueada por SHOW
    CHECK(shell.settingsVisible());
    CHECK_FALSE(shell.layerOpen());
}

TEST_CASE("ws353c layer: Close has its accessible name, a mode change closes the layer, focus is not kept",
          "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    shell.openLayer("one");
    CHECK(shell.layerHost().closeButton().getTitle() == "Cerrar");
    CHECK(shell.layerHost().closeButton().isInteractive());
    REQUIRE(shell.rack().onBeforeModeChange != nullptr);
    shell.rack().onBeforeModeChange(); // lo que dispara elegir otro modo en la franja de modos
    CHECK_FALSE(shell.layerOpen());
    // Sin ventana de escritorio (`isShowing()` falso) la shell no pide el foco; lo que se comprueba es que el
    // contenedor cerrado no lo conserva.
    CHECK_FALSE(shell.layerHost().hasKeyboardFocus(true));
}

TEST_CASE("ws353c layer: availability turning Locked from a view callback is safe", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    shell.openLayer("one");
    REQUIRE(shell.layerHost().view() != nullptr);
    auto* view = extension->last;
    view->action = [&]
    {
        // Lo que hace la shell cuando el registro avisa del cambio, pero desde dentro de un botón de la propia vista.
        extension->state = ext::Availability::Locked;
        for (auto& resolved : shell.rack().extensions().layers())
            if (resolved.contribution.id == "one")
                shell.layerHost().setAvailability(resolved, shell);
    };
    view->press(); // sigue usando sus miembros al volver
    CHECK(view->afterAction == 1);
    CHECK(shell.layerHost().showsLockCard());
    CHECK(shell.layerHost().view() == nullptr);
    CHECK(shell.layerHost().pendingDestructions() == 1); // la vista se destruye después, fuera de su callback
    pump();
    CHECK(shell.layerHost().pendingDestructions() == 0);
    CHECK(*extension->alive == 0);
}

TEST_CASE("ws353c layer: the lock card action is copied before it runs", "[ws353c-layer]")
{
    JuceFixture juce;
    auto extension = makeExt();
    extension->state = ext::Availability::Locked;
    ShellRig rig({extension});
    auto& shell = *rig.shell;
    shell.openLayer("one");
    REQUIRE(shell.layerHost().showsLockCard());
    std::string seen, seenAfter;
    shell.layerHost().onLockAction = [&](const std::string& actionId)
    {
        // La acción reescribe lo que la originó: el id recibido y la propia función siguen siendo válidos.
        shell.layerHost().onLockAction = nullptr;
        extension->state = ext::Availability::Available;
        for (auto& resolved : shell.rack().extensions().layers())
            if (resolved.contribution.id == "one")
                shell.layerHost().setAvailability(resolved, shell); // `lock_` pasa a estar vacío
        seen = actionId;
        shell.closeLayer();
        seenAfter = actionId;
    };
    shell.layerHost().lockButton().onClick();
    CHECK(seen == "test.load");
    CHECK(seenAfter == "test.load");
    CHECK_FALSE(shell.layerOpen());
}

TEST_CASE("ws353c layer: the header help zone covers the title and never the Close button", "[ws353c-layer]")
{
    JuceFixture juce;
    const std::vector<help::Entry> entries{{"test.layer.help", "Ayuda de la capa de prueba."}};
    REQUIRE(help::registerEntries(entries));
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto extension = makeExt();
        ShellRig rig({extension}, density);
        auto& shell = *rig.shell;
        shell.openLayer("one");
        auto& host = shell.layerHost();
        auto& zone = host.titleHelpZone();
        CHECK(zone.isVisible());
        CHECK(help::idOf(zone) == "test.layer.help");
        const auto close = host.closeButton().getBounds();
        CHECK_FALSE(zone.getBounds().intersects(close)); // el botón «Cerrar» conserva sus toques
        CHECK(zone.getRight() <= close.getX());
        CHECK(host.headerBounds().contains(zone.getBounds()));
        CHECK(zone.getWidth() > 0);
        // La ventana más estrecha: igual.
        shell.setSize(700, 600);
        CHECK_FALSE(host.titleHelpZone().getBounds().intersects(host.closeButton().getBounds()));
        // Sin texto registrado, la zona no se ve.
        shell.closeLayer();
        pump();
    }
    help::unregisterEntries(entries);
    auto extension = makeExt();
    ShellRig rig({extension});
    rig.shell->openLayer("one");
    CHECK_FALSE(rig.shell->layerHost().titleHelpZone().isVisible());
}
