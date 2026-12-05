// WS-269 (d2a): la disponibilidad de las extensiones se sigue en caliente y la paleta atenúa lo bloqueado. Una
// extensión FALSA (core/ui no sabe de licencias) lee `engineModules()` en `handleChange` y pasa de Available a Locked y
// vuelta con `MockEngine::setEngineModules`. Sin ventanas de escritorio ni entrada simulada. Nombres de TEST_CASE sólo
// ASCII.

#include "ExtTestSupport.h"
#include "backlinedsp/ui/CommandPalette.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/extension/ExtensionRegistry.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <iostream>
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

constexpr std::int64_t kNow = 1'800'000'000'000;
const char* const kModule = "ws269a.mod";

struct Counters
{
    int created = 0;
    int destroyed = 0;
};

class HotView final : public ext::ExtensionView
{
public:
    explicit HotView(std::shared_ptr<Counters> counters) : counters_(std::move(counters))
    {
        ++counters_->created;
    }
    ~HotView() override
    {
        ++counters_->destroyed;
    }
    int layoutFor(int width) override
    {
        (void)width;
        return 100;
    }

private:
    std::shared_ptr<Counters> counters_;
};

/// Extensión falsa que decide su disponibilidad leyendo el módulo `ws269a.mod` del motor: «locked» en su estado la
/// bloquea. Si `follow` es false, se queda con `fixed` y sólo cuenta los cambios.
class HotExtension final : public ext::UiExtension
{
public:
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return "ws269a.hot";
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return current;
    }
    [[nodiscard]] ext::LockInfo lockInfo() const override
    {
        ext::LockInfo info;
        info.title = "Función bloqueada de ejemplo";
        info.reason = "El motivo cambia con el estado: " + stateText;
        info.actionLabel = "Cargar algo…";
        info.actionId = "ws269a.load";
        info.line = line;
        info.badge = "Pro · sin licencia";
        info.actionHelpId = actionHelpId;
        return info;
    }
    void handleChange(const RackChange& change) override
    {
        ++changes;
        if (change.modules)
            ++moduleChanges;
        if (context == nullptr || !follow)
            return;
        const auto& modules = context->engineModules();
        const auto it = modules.state.find(kModule);
        stateText = it == modules.state.end() ? std::string() : it->second;
        current =
            stateText.find("locked") != std::string::npos ? ext::Availability::Locked : ext::Availability::Available;
    }
    void attach(ext::ExtensionContext& ctx) override
    {
        context = &ctx;
    }
    void detach() override
    {
        context = nullptr;
    }
    std::vector<ext::CutsTabContribution> cutsTabs() override
    {
        ext::CutsTabContribution tab;
        tab.id = "ws269a.tab";
        tab.title = "Caliente";
        tab.accessibleName = "Pestaña caliente";
        tab.helpId = "ws269a.tab";
        tab.create = [counters = counters](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView>
        { return std::make_unique<HotView>(counters); };
        return {std::move(tab)};
    }
    std::vector<ext::PaletteContribution> paletteCommands() override
    {
        ext::PaletteContribution command;
        command.id = "ws269a.open";
        command.title = "Abrir la función caliente";
        command.readOnlyWhenLocked = readOnlyPalette;
        command.run = [this](ext::ExtensionContext&) { ++runs; };
        return {std::move(command)};
    }
    [[nodiscard]] std::vector<help::Entry> helpEntries() const override
    {
        return {{"ws269a.tab", "Pestaña de la extensión caliente."}};
    }
    void runAction(std::string_view actionId, ext::ExtensionContext&) override
    {
        actions.emplace_back(actionId);
    }

    ext::Availability current = ext::Availability::Available;
    bool follow = true;
    bool readOnlyPalette = false;
    std::string stateText;
    std::string line;
    std::string actionHelpId;
    std::shared_ptr<Counters> counters = std::make_shared<Counters>();
    ext::ExtensionContext* context = nullptr;
    std::vector<std::string> actions;
    int changes = 0;
    int moduleChanges = 0;
    int runs = 0;
};

EngineModules moduleState(const std::string& json)
{
    EngineModules modules;
    modules.active = {kModule};
    modules.state[kModule] = json;
    return modules;
}

ext::UiExtensions only(std::shared_ptr<ext::UiExtension> extension)
{
    ext::UiExtensions list;
    list.push_back(std::move(extension));
    return list;
}

struct RackRig
{
    explicit RackRig(ext::UiExtensions extensions)
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        RackViewOptions options;
        options.animate = false;
        options.extensions = std::move(extensions);
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1366, 768);
        rack->setVisible(true);
        rack->topBar().setClock([] { return kNow; });
        rack->cutsPanel().setClock([] { return kNow; });
        engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
    }
    void openTab()
    {
        auto& counter = rack->topBar().cutsCounter();
        REQUIRE(counter.onClick);
        counter.onClick();
        rack->cutsPanel().setTab("ws269a.tab");
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// CA-a1 y CA-a2
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws269a availability follows the extension", "[ws269a][ws269a-hot]")
{
    auto fake = std::make_shared<HotExtension>();
    RackRig rig(only(fake));
    auto& panel = rig.rack->cutsPanel();
    REQUIRE(panel.hasTabBar());
    const auto tabsBefore = panel.tabIds();

    // Con el panel CERRADO la extensión también recibe el cambio, y la pestaña ya sale atenuada al abrirlo.
    CHECK_FALSE(panel.isOpen());
    rig.engine->setEngineModules(moduleState("estado available"));
    CHECK(fake->moduleChanges == 1);
    CHECK(fake->current == ext::Availability::Available);
    rig.openTab();
    REQUIRE(panel.tabId() == "ws269a.tab");
    auto* button = panel.tabButtonFor("ws269a.tab");
    REQUIRE(button != nullptr);
    CHECK(button->getAlpha() == Catch::Approx(1.0f));
    CHECK_FALSE(panel.lockCardShown("ws269a.tab"));
    CHECK(panel.extensionView("ws269a.tab") != nullptr);
    CHECK(fake->counters->created == 1);
    std::cout << "ws269a estado=available tabs=" << panel.tabIds().size() << " alfa=" << button->getAlpha()
              << " tarjeta=" << panel.lockCardShown("ws269a.tab")
              << " vista=" << (panel.extensionView("ws269a.tab") != nullptr) << "\n";

    // Available -> Locked: alfa 0,6, tarjeta con título, motivo y botón, y la vista ya no existe. La pestaña sigue
    // abierta.
    rig.engine->setEngineModules(moduleState("estado locked"));
    CHECK(fake->current == ext::Availability::Locked);
    CHECK(panel.tabIds() == tabsBefore);
    CHECK(panel.tabId() == "ws269a.tab");
    button = panel.tabButtonFor("ws269a.tab");
    REQUIRE(button != nullptr);
    CHECK(button->getAlpha() == Catch::Approx(0.6f));
    REQUIRE(panel.lockCardShown("ws269a.tab"));
    const auto text = panel.lockCardText("ws269a.tab");
    CHECK(text.contains("Función bloqueada de ejemplo"));
    CHECK(text.contains("estado locked"));
    CHECK(text.contains("Cargar algo"));
    CHECK(panel.extensionView("ws269a.tab") == nullptr);
    CHECK(fake->counters->destroyed == 1);
    std::cout << "ws269a estado=locked tabs=" << panel.tabIds().size() << " alfa=" << button->getAlpha()
              << " tarjeta=" << panel.lockCardShown("ws269a.tab")
              << " vista=" << (panel.extensionView("ws269a.tab") != nullptr) << "\n";

    // Locked -> Locked con otro motivo: la tarjeta se rehace con el motivo nuevo.
    rig.engine->setEngineModules(moduleState("otro locked"));
    CHECK(panel.lockCardText("ws269a.tab").contains("otro locked"));

    // Locked -> Available: la tarjeta se va y la vista se crea de nuevo; la pestaña sigue abierta.
    rig.engine->setEngineModules(moduleState("estado available"));
    CHECK(fake->current == ext::Availability::Available);
    CHECK(panel.tabIds() == tabsBefore);
    CHECK(panel.tabId() == "ws269a.tab");
    CHECK_FALSE(panel.lockCardShown("ws269a.tab"));
    CHECK(panel.extensionView("ws269a.tab") != nullptr);
    CHECK(fake->counters->created == 2);
    CHECK(panel.tabButtonFor("ws269a.tab")->getAlpha() == Catch::Approx(1.0f));
    std::cout << "ws269a estado=available(vuelta) alfa=" << panel.tabButtonFor("ws269a.tab")->getAlpha()
              << " tarjeta=" << panel.lockCardShown("ws269a.tab")
              << " vista=" << (panel.extensionView("ws269a.tab") != nullptr) << "\n";
}

TEST_CASE_METHOD(JuceFixture, "ws269a no rebuild without a real change", "[ws269a][ws269a-hot]")
{
    auto fake = std::make_shared<HotExtension>();
    RackRig rig(only(fake));
    rig.engine->setEngineModules(moduleState("estado available"));
    rig.openTab();
    auto& panel = rig.rack->cutsPanel();
    int changed = 0;
    rig.rack->onExtensionsChanged = [&] { ++changed; };
    auto* view = panel.extensionView("ws269a.tab");
    REQUIRE(view != nullptr);

    // 100 cambios de la fuente (módulos con otro texto, `top` y canales) que no tocan la disponibilidad.
    const auto before = fake->changes;
    for (int i = 0; i < 100; ++i)
    {
        switch (i % 3)
        {
        case 0:
            rig.engine->setEngineModules(moduleState("estado available " + std::to_string(i)));
            break;
        case 1:
            rig.engine->injectEngineAudio(48000.0, 128 + (i % 2));
            break;
        default:
            (void)rig.engine->setMute(rig.engine->state().channels.front().id, (i % 2) == 0);
            break;
        }
    }
    CHECK(fake->changes - before >= 34); // la extensión los recibió (los de módulos, siempre)
    CHECK(panel.extensionView("ws269a.tab") == view);
    CHECK(fake->counters->created == 1);
    CHECK(changed == 0);

    // Un cambio real lo llama una vez.
    rig.engine->setEngineModules(moduleState("estado locked"));
    CHECK(changed == 1);
    rig.engine->setEngineModules(moduleState("estado locked"));
    CHECK(changed == 1); // el mismo valor: ni se avisa
    rig.engine->setEngineModules(moduleState("estado available"));
    CHECK(changed == 2);
}

// ---------------------------------------------------------------------------------------------------------------------
// CA-a3
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("ws269a hidden is decided at attach", "[ws269a][ws269a-hidden]")
{
    testing::NullExtensionContext context;
    const RackChange change;

    // Oculta al adjuntar y luego Available: sigue oculta y se anota.
    {
        HotExtension fake;
        fake.follow = false;
        fake.current = ext::Availability::Hidden;
        ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
        registry.attach(context);
        CHECK(fake.context == nullptr); // no se adjuntó
        CHECK(help::find("ws269a.tab") == nullptr);
        fake.current = ext::Availability::Available;
        CHECK_FALSE(registry.handleChange(change)); // nada que rehacer
        CHECK(fake.changes == 0);                   // la oculta no recibe cambios
        CHECK(registry.effectiveAvailability(fake) == ext::Availability::Hidden);
        CHECK(registry.cutsTabs().empty());
        CHECK(registry.paletteCommands(true, false).empty());
        CHECK(registry.rejected().size() == 1);
        (void)registry.handleChange(change);
        CHECK(registry.rejected().size() == 1); // se anota una sola vez
        CHECK(help::find("ws269a.tab") == nullptr);
        registry.detach();
    }

    // Available al adjuntar y luego Hidden: se trata como Locked, se anota y la ayuda no cambia.
    {
        HotExtension fake;
        fake.follow = false;
        ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
        registry.attach(context);
        REQUIRE(help::find("ws269a.tab") != nullptr);
        CHECK(fake.context == &context);
        fake.current = ext::Availability::Hidden;
        CHECK(registry.handleChange(change)); // cambió lo que se ve (Available -> Locked)
        CHECK(fake.changes == 1);
        CHECK(registry.effectiveAvailability(fake) == ext::Availability::Locked);
        const auto tabs = registry.cutsTabs();
        REQUIRE(tabs.size() == 1);
        CHECK(tabs.front().availability == ext::Availability::Locked);
        CHECK(registry.paletteCommands(true, false).size() == 1);
        CHECK(registry.rejected().size() == 1);
        CHECK(help::find("ws269a.tab") != nullptr); // la ayuda registrada no cambia
        // Y de vuelta a Available: otra vez Available, sin anotar de nuevo.
        fake.current = ext::Availability::Available;
        CHECK(registry.handleChange(change));
        CHECK(registry.effectiveAvailability(fake) == ext::Availability::Available);
        CHECK(registry.rejected().size() == 1);
        registry.detach();
        CHECK(help::find("ws269a.tab") == nullptr);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// CA-a4
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws269a the palette dims locked entries", "[ws269a][ws269a-palette]")
{
    testing::NullExtensionContext context;
    HotExtension fake;
    fake.follow = false;
    ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
    registry.attach(context);

    // Available: ni atenuada ni rótulo.
    auto commands = registry.paletteCommands(true, false);
    REQUIRE(commands.size() == 1);
    CHECK_FALSE(commands.front().dimmed);
    CHECK(commands.front().hint.empty());

    // Locked: atenuada y el rótulo en `hint`.
    fake.current = ext::Availability::Locked;
    commands = registry.paletteCommands(true, false);
    REQUIRE(commands.size() == 1);
    CHECK(commands.front().dimmed);
    CHECK(commands.front().hint == "Pro · sin licencia");
    CHECK(commands.front().action == PaletteAction::Extension);

    // El nombre accesible de la fila atenuada incluye el rótulo; el de una normal, sólo el título.
    CommandPalette palette;
    palette.open(commands);
    REQUIRE(palette.results().size() == 1);
    CHECK(palette.rowAccessibleName(0) == juce::String::fromUTF8("Abrir la función caliente, Pro · sin licencia"));
    CHECK(palette.rowAccessibleName(5).isEmpty());
    PaletteCommand plain;
    plain.title = "Normal";
    plain.hint = "Ctrl+K";
    palette.open({plain});
    CHECK(palette.rowAccessibleName(0) == juce::String("Normal"));

    // Al elegirla sin readOnlyWhenLocked: la línea de motivo dice `line`; sin `line`, «título. motivo» como antes.
    fake.line = "Función de ejemplo: la prueba terminó el 14 dic 2026.";
    fake.stateText = "motivo";
    CHECK(registry.runPaletteCommand("ws269a.open", context));
    REQUIRE(context.notices.size() == 1);
    CHECK(context.notices.back() == "Función de ejemplo: la prueba terminó el 14 dic 2026.");
    CHECK(fake.runs == 0);
    fake.line.clear();
    CHECK(registry.runPaletteCommand("ws269a.open", context));
    REQUIRE(context.notices.size() == 2);
    CHECK(context.notices.back() == "Función bloqueada de ejemplo. El motivo cambia con el estado: motivo");

    // Con readOnlyWhenLocked se ejecuta.
    fake.readOnlyPalette = true;
    CHECK(registry.runPaletteCommand("ws269a.open", context));
    CHECK(fake.runs == 1);
    CHECK(context.notices.size() == 2);
    registry.detach();
}

// ---------------------------------------------------------------------------------------------------------------------
// CA-a5
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws269a lock card action help", "[ws269a][ws269a-help]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        juce::Component root;
        CortesPanel panel;
        root.setSize(1366, 768);
        root.addChildComponent(panel);
        panel.setBounds(root.getLocalBounds());
        panel.setStyle(ThemeMode::Dark, density, TextScale::Normal);
        panel.setClock([] { return kNow; });
        panel.onRequestLog = [](std::uint64_t) {};
        testing::NullExtensionContext context;

        HotExtension fake;
        fake.follow = false;
        fake.current = ext::Availability::Locked;
        fake.actionHelpId = "ws269a.tab"; // un id registrado (la tarjeta lo toma como ayuda del botón)
        panel.setExtensionTabs(testing::tabSpecsOf(fake, context));
        panel.open({1000, 4, 120, layoutFor(density, TextScale::Normal).ctl});
        panel.setTab("ws269a.tab");
        auto* action = panel.lockActionButton("ws269a.tab");
        REQUIRE(action != nullptr);
        CHECK(help::idOf(*action) == "ws269a.tab");

        // Sin actionHelpId: ninguna propia.
        fake.actionHelpId.clear();
        panel.setExtensionTabs(testing::tabSpecsOf(fake, context));
        panel.setTab("ws269a.tab");
        action = panel.lockActionButton("ws269a.tab");
        REQUIRE(action != nullptr);
        CHECK(help::idOf(*action).isEmpty());
    }
}
