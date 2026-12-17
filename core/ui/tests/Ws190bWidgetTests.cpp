// WS-190 (parte b): enchufe de la interfaz (ADR-0015, I1), sin ventanas de escritorio y sobre MockEngine. Una extensión
// FALSA (core/ui no sabe de licencias: sólo ve Availability y LockInfo) aporta una pestaña del panel de cortes, una
// entrada de la paleta, textos de ayuda y el detalle de un corte, en cada estado: Available, Locked, Locked con
// `readOnlyWhenLocked` y Hidden. Sin ninguna extensión el panel de cortes no tiene barra de pestañas y se comporta como
// si «Procesos» no existiera. Ids de ayuda repetidos: se rechazan enteros, sin romper nada (decisión documentada en
// HelpTexts.h). Nada abre ventanas, dispositivos ni simula entrada. Nombres de TEST_CASE sólo ASCII.

#include "ExtTestSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/extension/ExtensionRegistry.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

/// Lo que la vista falsa cuenta (vive más que la vista).
struct Counters
{
    int created = 0;
    int destroyed = 0;
    int changes = 0;
    std::vector<bool> shown;
    std::vector<std::int64_t> ticks;
};

class FakeView final : public ext::ExtensionView
{
public:
    explicit FakeView(std::shared_ptr<Counters> counters) : counters_(std::move(counters))
    {
        ++counters_->created;
        setTitle("Vista falsa");
    }
    ~FakeView() override
    {
        ++counters_->destroyed;
    }
    int layoutFor(int width) override
    {
        lastWidth = width;
        return 100;
    }
    void shownChanged(bool shown) override
    {
        counters_->shown.push_back(shown);
    }
    void handleChange(const RackChange& change) override
    {
        (void)change;
        ++counters_->changes;
    }
    void tick(std::int64_t nowMs) override
    {
        counters_->ticks.push_back(nowMs);
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(colour(tokens().surface3));
    }
    int lastWidth = 0;

private:
    std::shared_ptr<Counters> counters_;
};

/// La extensión falsa: una pestaña, una entrada de paleta, una capa, una sección de Ajustes, ayuda y detalle de corte.
class FakeExtension : public ext::UiExtension
{
public:
    explicit FakeExtension(std::string extensionId = "ws190b.fake") : id_(std::move(extensionId))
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
        return {"Función de BacklineDSP Pro", "Esta instalación no tiene una licencia válida.", "Cargar licencia…",
                "ws190b.load"};
    }
    void runAction(std::string_view actionId, ext::ExtensionContext& context) override
    {
        actions.emplace_back(actionId);
        lastContext = &context;
    }
    std::vector<ext::CutsTabContribution> cutsTabs() override
    {
        ext::CutsTabContribution tab;
        tab.id = tabId;
        tab.title = "Falsa";
        tab.accessibleName = "Pestaña de la extensión falsa";
        tab.helpId = "ws190b.tab";
        tab.readOnlyWhenLocked = readOnly;
        tab.create = [counters = counters](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView>
        { return std::make_unique<FakeView>(counters); };
        return {std::move(tab)};
    }
    std::vector<ext::LayerContribution> layers() override
    {
        ext::LayerContribution layer;
        layer.id = "ws190b.layer";
        layer.title = "Capa falsa";
        layer.readOnlyWhenLocked = readOnly;
        return {std::move(layer)};
    }
    std::vector<ext::PaletteContribution> paletteCommands() override
    {
        ext::PaletteContribution command;
        command.id = paletteId;
        command.title = "Abrir la extensión falsa";
        command.alias = "prueba ficticia";
        command.needsLink = needsLink;
        command.allowedInShow = allowedInShow;
        command.readOnlyWhenLocked = readOnly;
        command.run = [this, tab = tabId](ext::ExtensionContext& context)
        {
            ++runs;
            context.openCutsPanel(tab);
        };
        return {std::move(command)};
    }
    std::vector<ext::SettingsContribution> settingsSections() override
    {
        ext::SettingsContribution section;
        section.id = "ws190b.settings";
        section.title = "Sección falsa";
        section.readOnlyWhenLocked = readOnly;
        return {std::move(section)};
    }
    [[nodiscard]] std::vector<help::Entry> helpEntries() const override
    {
        return {{"ws190b.tab", "Pestaña de la extensión falsa."},
                {"ws190b.extra", "Otro texto de la extensión falsa."}};
    }
    [[nodiscard]] std::string cutDetail(const CutEntry& entry) const override
    {
        return detail.empty() ? std::string() : detail + " " + std::to_string(entry.seq);
    }
    void attach(ext::ExtensionContext& context) override
    {
        ++attaches;
        lastContext = &context;
    }
    void detach() override
    {
        ++detaches;
    }

    // Lo que las pruebas mueven y miran.
    ext::Availability state = ext::Availability::Available;
    bool readOnly = false;
    bool needsLink = false;
    bool allowedInShow = true;
    std::string tabId = "ws190b.tab";
    std::string paletteId = "ws190b.open";
    std::string detail;
    std::shared_ptr<Counters> counters = std::make_shared<Counters>();
    std::vector<std::string> actions;
    ext::ExtensionContext* lastContext = nullptr;
    int attaches = 0;
    int detaches = 0;
    int runs = 0;

private:
    std::string id_;
};

CutEntry cutEntry(std::uint64_t seq, CutKind kind = CutKind::Late)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.source = "callback";
    e.valueMs = 23.0;
    e.periodMs = 2.667;
    e.msSinceStreamStart = 220'000.0;
    e.atMs = kNow - 60'000;
    e.wallTimeMs = kNow - 60'000;
    e.wallTime = "2026-11-12T21:07:42.000+01:00";
    return e;
}

CutEntry markEntry(std::uint64_t seq)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Reset;
    e.wallTime = "2026-11-12T21:04:10.000+01:00";
    e.wallTimeMs = kNow - 600'000;
    return e;
}

CutsSummary someCuts()
{
    CutsSummary s;
    s.known = true;
    s.late = 2;
    s.total = 2;
    s.since = CutsSince{0, kNow - 600'000, "2026-11-12T21:04:10.000+01:00", SinceReason::Open};
    s.last = cutEntry(3);
    s.lastSeq = 3;
    return s;
}

CortesContext asioContext()
{
    CortesContext c;
    c.backend = "ASIO";
    c.engine = EngineState::Running;
    c.bufferSize = 128;
    c.bufferSizes = {64, 128, 256, 512};
    c.sampleRate = 48000.0;
    return c;
}

CutsLog loadedLog(const std::vector<CutEntry>& entries)
{
    CutsLog log;
    CutsLogReply reply;
    reply.entries = entries;
    reply.lastSeq = entries.empty() ? 0 : entries.back().seq;
    cuts::mergeLog(log, reply);
    return log;
}

/// Un panel de cortes suelto con las pestañas de las extensiones dadas (sin Rack).
struct PanelRig
{
    explicit PanelRig(Density d = Density::Normal, int w = 1366, int h = 768) : density(d), width(w)
    {
        root.setSize(w, h);
        root.addChildComponent(panel);
        panel.setBounds(root.getLocalBounds());
        panel.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        panel.setClock([this] { return now; });
        panel.onRequestLog = [](std::uint64_t) {};
        panel.setState(someCuts(), asioContext());
        panel.setLog(loadedLog({markEntry(1), cutEntry(2), cutEntry(3)}));
    }
    void mount(ext::UiExtension& extension)
    {
        panel.setExtensionTabs(testing::tabSpecsOf(extension, context));
    }
    void open()
    {
        panel.open({width - 300, 4, 120, layoutFor(density, TextScale::Normal).ctl});
    }
    juce::Component root;
    CortesPanel panel;
    testing::NullExtensionContext context;
    Density density;
    int width;
    std::int64_t now = kNow;
};

struct RackRig
{
    explicit RackRig(ext::UiExtensions extensions = {}, Density d = Density::Normal)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.extensions = std::move(extensions);
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1366, 768);
        rack->setVisible(true);
        rack->topBar().setClock([] { return kNow; });
        rack->cutsPanel().setClock([] { return kNow; });
        engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
        engine->injectCutsLog({markEntry(1), cutEntry(2), cutEntry(3)});
        engine->injectCuts(someCuts());
    }
    void tapCounter()
    {
        auto& counter = rack->topBar().cutsCounter();
        REQUIRE(counter.onClick);
        counter.onClick();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

struct ShellRig
{
    explicit ShellRig(ext::UiExtensions extensions = {})
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.extensions = std::move(extensions);
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 900);
        shell->setTextFocusProbe([] { return false; });
        shell->setVisible(true);
        shell->refresh(now);
        shell->rack().cutsPanel().setClock([] { return kNow; });
        engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
        engine->injectCutsLog({markEntry(1), cutEntry(2), cutEntry(3)});
        engine->injectCuts(someCuts());
        now += 100;
        shell->refresh(now);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

ext::UiExtensions only(std::shared_ptr<ext::UiExtension> extension)
{
    ext::UiExtensions list;
    list.push_back(std::move(extension));
    return list;
}

bool hasAction(const std::vector<PaletteCommand>& list, PaletteAction a)
{
    return std::any_of(list.begin(), list.end(), [a](const PaletteCommand& c) { return c.action == a; });
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// CA-b2: sin ninguna extensión, el panel de cortes no tiene barra de pestañas y «Procesos» no existe
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws190b without extensions the cuts panel has no tab bar and Procesos does not exist",
                 "[ws190b][ws190b-none]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        PanelRig bare(density, 1366, 3000);
        bare.open();
        CHECK_FALSE(bare.panel.hasTabBar());
        CHECK(bare.panel.tabIds() == std::vector<std::string>{"cortes"});
        CHECK(bare.panel.tabButtonFor("test.processes") == nullptr);
        CHECK_FALSE(bare.panel.tabButtonFor("")->isVisible()); // el botón «Cortes» sólo se pinta con barra
        bare.panel.setTab("test.processes");                   // sin la extensión no hay a dónde ir
        CHECK(bare.panel.tabId().empty());

        // Con una pestaña aportada la tarjeta crece exactamente lo que ocupa la barra (control + hueco).
        PanelRig with(density, 1366, 3000);
        FakeExtension fake;
        with.mount(fake);
        with.open();
        CHECK(with.panel.hasTabBar());
        const auto& m = layoutFor(density, TextScale::Normal);
        CHECK(with.panel.cardBounds().getHeight() - bare.panel.cardBounds().getHeight() == m.ctl + m.gap);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws190b without extensions a Rack offers no tab, no palette entry and no process detail",
                 "[ws190b][ws190b-none]")
{
    RackRig rig;
    rig.tapCounter();
    auto& panel = rig.rack->cutsPanel();
    REQUIRE(panel.isOpen());
    CHECK_FALSE(panel.hasTabBar());
    CHECK(rig.rack->extensions().empty());
    CHECK(rig.rack->extensions().cutsTabs().empty());
    CHECK(rig.rack->extensions().paletteCommands(true, false).empty());
    rig.rack->openCutsPanelOn(
        "test.processes"); // lo que hace la entrada de la paleta de la Pro: sin ella no hay pestaña
    CHECK(panel.tabId().empty());
    // Sin extensiones ningún corte lleva detalle aportado.
    panel.setFilter(cuts::HistoryFilter::All);
    panel.tickOnce();
    for (const auto& row : panel.historyRows())
        CHECK(row.extension.empty());
    CHECK(rig.rack->extensions().cutDetail(cutEntry(3)).empty());
}

TEST_CASE_METHOD(JuceFixture, "ws190b without extensions the palette of the window has no contributed entry",
                 "[ws190b][ws190b-none]")
{
    ShellRig rig;
    rig.shell->openPalette();
    REQUIRE(rig.shell->paletteVisible());
    const auto& list = rig.shell->palette().results();
    CHECK_FALSE(hasAction(list, PaletteAction::Extension));
    CHECK(std::none_of(list.begin(), list.end(),
                       [](const PaletteCommand& c) { return c.title.find("Procesos") != std::string::npos; }));
}

// ---------------------------------------------------------------------------------------------------------------------
// CA-b1: la extensión falsa aporta una pestaña, una entrada de paleta, ayuda y detalle de corte
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws190b fake extension adds a tab to the cuts panel and follows its life cycle",
                 "[ws190b][ws190b-tab]")
{
    PanelRig rig;
    FakeExtension fake;
    rig.mount(fake);
    CHECK(rig.panel.hasTabBar());
    CHECK(rig.panel.tabIds() == std::vector<std::string>{"cortes", "ws190b.tab"});
    CHECK(fake.counters->created == 0); // la vista se crea al verse por primera vez
    rig.open();
    CHECK(rig.panel.tabId().empty()); // el contador abre siempre «Cortes»
    CHECK(fake.counters->created == 0);

    auto* button = rig.panel.tabButtonFor("ws190b.tab");
    REQUIRE(button != nullptr);
    CHECK(button->isVisible());
    button->onClick();
    CHECK(rig.panel.tabId() == "ws190b.tab");
    REQUIRE(fake.counters->created == 1);
    CHECK(fake.counters->shown == std::vector<bool>{true});
    auto* view = rig.panel.extensionView("ws190b.tab");
    REQUIRE(view != nullptr);
    CHECK(view->isVisible());
    CHECK(rig.panel.lockCardShown("ws190b.tab") == false); // Available: sin tarjeta
    // El cuerpo mide lo que pidió la vista y el contenedor le pone el ancho.
    CHECK(view->getHeight() == 100);
    CHECK(static_cast<FakeView*>(view)->lastWidth > 0);

    // Reloj de 1 s del contenedor y cambios de la fuente llegan a la vista a la vista.
    rig.now += 1000;
    rig.panel.tickOnce();
    REQUIRE_FALSE(fake.counters->ticks.empty());
    CHECK(fake.counters->ticks.back() == rig.now);
    rig.panel.handleChange(RackChange{});
    CHECK(fake.counters->changes == 1);

    // Volver a «Cortes» la deja de mostrar; cerrar y reabrir no la recrea.
    rig.panel.tabButtonFor("")->onClick();
    CHECK(rig.panel.tabId().empty());
    CHECK(fake.counters->shown == std::vector<bool>{true, false});
    rig.panel.setTab("ws190b.tab");
    CHECK(fake.counters->shown == std::vector<bool>{true, false, true});
    rig.panel.close();
    CHECK(fake.counters->shown == std::vector<bool>{true, false, true, false});
    CHECK(fake.counters->created == 1);
    rig.open();
    CHECK(rig.panel.tabId().empty());
    // Un id que nadie aporta se ignora.
    rig.panel.setTab("no.existe");
    CHECK(rig.panel.tabId().empty());
    // Quitar las pestañas devuelve el panel a «Cortes» sin barra.
    rig.panel.setTab("ws190b.tab");
    rig.panel.setExtensionTabs({});
    CHECK(rig.panel.tabId().empty());
    CHECK_FALSE(rig.panel.hasTabBar());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws190b the Rack builds the tab from the registry and refreshes when availability changes",
                 "[ws190b][ws190b-tab]")
{
    auto fake = std::make_shared<FakeExtension>();
    RackRig rig(only(fake));
    CHECK(fake->attaches == 1);
    auto& panel = rig.rack->cutsPanel();
    CHECK(panel.hasTabBar());
    rig.tapCounter();
    panel.setTab("ws190b.tab");
    REQUIRE(panel.tabId() == "ws190b.tab");
    // Pasa a Hidden y la app lo avisa: la pestaña desaparece y el panel vuelve a «Cortes».
    fake->state = ext::Availability::Hidden;
    rig.rack->refreshExtensions();
    CHECK_FALSE(panel.hasTabBar());
    CHECK(panel.tabId().empty());
    // Vuelve a Available: reaparece (la vista se crea de nuevo al elegirla).
    fake->state = ext::Availability::Available;
    rig.rack->refreshExtensions();
    CHECK(panel.hasTabBar());
}

TEST_CASE_METHOD(JuceFixture, "ws190b fake extension adds an entry to the palette and runs it through the context",
                 "[ws190b][ws190b-palette]")
{
    auto fake = std::make_shared<FakeExtension>();
    ShellRig rig(only(fake));
    rig.shell->openPalette();
    REQUIRE(rig.shell->paletteVisible());
    auto& palette = rig.shell->palette();
    palette.setQuery("falsa");
    REQUIRE_FALSE(palette.results().empty());
    CHECK(palette.results().front().action == PaletteAction::Extension);
    CHECK(palette.results().front().extensionId == "ws190b.open");
    palette.setQuery("ficticia"); // por el alias, que no se ve
    REQUIRE_FALSE(palette.results().empty());
    CHECK(palette.results().front().extensionId == "ws190b.open");
    palette.setQuery("falsa");
    CHECK(palette.runSelected());
    CHECK(fake->runs == 1);
    // La entrada abrió el panel de cortes en la pestaña de la extensión, por el contexto de la ventana.
    auto& panel = rig.shell->rack().cutsPanel();
    CHECK(panel.isOpen());
    CHECK(panel.tabId() == "ws190b.tab");
    CHECK(fake->lastContext == rig.shell.get()); // attach recibió la ventana como contexto
}

TEST_CASE("ws190b the palette entry respects link and SHOW as the extension asks", "[ws190b][ws190b-palette]")
{
    FakeExtension fake;
    fake.needsLink = true;
    fake.allowedInShow = false;
    ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
    CHECK(registry.paletteCommands(true, false).size() == 1);
    CHECK(registry.paletteCommands(false, false).empty()); // sin enlace
    CHECK(registry.paletteCommands(true, true).empty());   // con SHOW
    fake.needsLink = false;
    fake.allowedInShow = true;
    CHECK(registry.paletteCommands(false, true).size() == 1);
}

TEST_CASE("ws190b help entries of an extension are registered, found, and a repeated id is rejected whole",
          "[ws190b][ws190b-help]")
{
    // Las de core no se tocan y no incluyen las aportadas.
    REQUIRE(help::find("topbar.show") != nullptr);
    CHECK(help::find("ws190b.tab") == nullptr);
    {
        FakeExtension fake;
        testing::NullExtensionContext context;
        ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
        registry.attach(context);
        REQUIRE(help::find("ws190b.tab") != nullptr);
        CHECK(std::string(help::find("ws190b.tab")->text) == "Pestaña de la extensión falsa.");
        CHECK(help::find("ws190b.extra") != nullptr);
        CHECK(help::registeredEntries().size() == 2);
        CHECK(registry.rejected().empty());
        CHECK(fake.attaches == 1);

        // Un id repetido (de core o de otra contribución) rechaza el lote ENTERO y no rompe nada.
        CHECK_FALSE(help::registerEntries({{"ws190b.nueva", "Texto nuevo."}, {"ws190b.tab", "Repetido."}}));
        CHECK(help::find("ws190b.nueva") == nullptr);
        CHECK(std::string(help::find("ws190b.tab")->text) == "Pestaña de la extensión falsa.");
        CHECK_FALSE(help::registerEntries({{"topbar.show", "No debe pisar a core."}}));
        CHECK(help::find("topbar.show")->text != "No debe pisar a core.");
        CHECK_FALSE(help::registerEntries({{"ws190b.lote", "Uno."}, {"ws190b.lote", "Dos."}})); // repetido en el lote
        CHECK(help::find("ws190b.lote") == nullptr);
        // Un lote correcto entra y se retira.
        CHECK(help::registerEntries({{"ws190b.suelta", "Suelta."}}));
        REQUIRE(help::find("ws190b.suelta") != nullptr);
        help::unregisterEntries({{"ws190b.suelta", "Suelta."}});
        CHECK(help::find("ws190b.suelta") == nullptr);

        // Dos extensiones con el mismo id de ayuda: la segunda se rechaza y el registro lo anota.
        FakeExtension other("ws190b.otra");
        other.tabId = "ws190b.tab2";
        other.paletteId = "ws190b.open2";
        ext::ExtensionRegistry second({std::shared_ptr<ext::UiExtension>(&other, [](ext::UiExtension*) {})});
        second.attach(context);
        REQUIRE_FALSE(second.rejected().empty());
        CHECK(second.rejected().front().find("ayuda rechazada") != std::string::npos);
        CHECK(other.attaches == 1); // rechazar la ayuda no impide el resto de la extensión

        // Al soltar el registro se retiran sus textos.
        registry.detach();
        CHECK(fake.detaches == 1);
        CHECK(help::find("ws190b.tab") == nullptr);
        CHECK(help::find("ws190b.extra") == nullptr);
        second.detach();
    }
    CHECK(help::registeredEntries().empty());
    CHECK(help::find("topbar.show") != nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws190b the tab button carries the help text the extension registered",
                 "[ws190b][ws190b-help]")
{
    auto fake = std::make_shared<FakeExtension>();
    RackRig rig(only(fake));
    auto* button = rig.rack->cutsPanel().tabButtonFor("ws190b.tab");
    REQUIRE(button != nullptr);
    CHECK(help::idOf(*button) == "ws190b.tab");
    CHECK(help::textFor(button) == juce::String::fromUTF8("Pestaña de la extensión falsa."));
}

TEST_CASE_METHOD(JuceFixture, "ws190b cutDetail of the extension reaches the detail of a cut in the history",
                 "[ws190b][ws190b-cutdetail]")
{
    FakeExtension fake;
    fake.detail = "Dato de la extensión del corte";
    ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
    PanelRig rig;
    rig.panel.setCutDetailProvider([&registry](const CutEntry& e) { return registry.cutDetail(e); });
    rig.panel.setFilter(cuts::HistoryFilter::All);
    rig.open();
    bool sawCut = false;
    for (const auto& row : rig.panel.historyRows())
    {
        if (row.seq == 2 || row.seq == 3)
        {
            sawCut = true;
            CHECK(row.extension == "Dato de la extensión del corte " + std::to_string(row.seq));
        }
        else
        {
            CHECK(row.extension.empty()); // una marca de reinicio no es un corte
        }
    }
    CHECK(sawCut);
    // El texto se ve al abrir el detalle de la fila (el panel lo mide en la fila seleccionada).
    const auto collapsed = rig.panel.historyRowBounds();
    rig.panel.selectHistoryRow(3);
    const auto expanded = rig.panel.historyRowBounds();
    REQUIRE(collapsed.size() == expanded.size());
    int grew = 0;
    for (std::size_t i = 0; i < collapsed.size(); ++i)
        grew += expanded[i].getHeight() - collapsed[i].getHeight();
    CHECK(grew > 0);

    // Locked y Hidden no aportan nada al detalle: sólo se pide a las Available.
    fake.state = ext::Availability::Locked;
    CHECK(registry.cutDetail(cutEntry(3)).empty());
    fake.state = ext::Availability::Hidden;
    CHECK(registry.cutDetail(cutEntry(3)).empty());
    fake.state = ext::Availability::Available;
    CHECK_FALSE(registry.cutDetail(cutEntry(3)).empty());
    // Sin proveedor, las filas no cambian.
    rig.panel.setCutDetailProvider({});
    for (const auto& row : rig.panel.historyRows())
        CHECK(row.extension.empty());
}

// ---------------------------------------------------------------------------------------------------------------------
// Locked, readOnlyWhenLocked y Hidden
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws190b Locked shows the LockInfo card instead of the view and runs its action",
                 "[ws190b][ws190b-locked]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        PanelRig rig(density);
        FakeExtension fake;
        fake.state = ext::Availability::Locked;
        rig.mount(fake);
        rig.open();
        auto* button = rig.panel.tabButtonFor("ws190b.tab");
        REQUIRE(button != nullptr);
        CHECK(button->getAlpha() < 1.0f); // atenuada
        button->onClick();
        REQUIRE(rig.panel.tabId() == "ws190b.tab");
        CHECK(rig.panel.lockCardShown("ws190b.tab"));
        const auto text = rig.panel.lockCardText("ws190b.tab");
        CHECK(text.contains("Función de BacklineDSP Pro"));   // título
        CHECK(text.contains("no tiene una licencia válida")); // motivo
        CHECK(text.contains("Cargar licencia"));              // botón
        // En lugar de la vista: ni se creó.
        CHECK(rig.panel.extensionView("ws190b.tab") == nullptr);
        CHECK(fake.counters->created == 0);
        // El botón llama a runAction con el actionId y el contexto de la ventana.
        auto* action = rig.panel.lockActionButton("ws190b.tab");
        REQUIRE(action != nullptr);
        CHECK(action->isVisible());
        CHECK(action->getHeight() >= layoutFor(density, TextScale::Normal).ctl); // objetivo táctil
        action->onClick();
        REQUIRE(fake.actions.size() == 1);
        CHECK(fake.actions.front() == "ws190b.load");
        CHECK(fake.lastContext == &rig.context);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws190b Locked without an action label shows the card with no button",
                 "[ws190b][ws190b-locked]")
{
    struct NoButton final : FakeExtension
    {
        using FakeExtension::FakeExtension;
        [[nodiscard]] ext::LockInfo lockInfo() const override
        {
            return {"Función bloqueada", "Sin licencia.", "", ""};
        }
    };
    PanelRig rig;
    NoButton fake;
    fake.state = ext::Availability::Locked;
    rig.mount(fake);
    rig.open();
    rig.panel.setTab("ws190b.tab");
    CHECK(rig.panel.lockCardShown("ws190b.tab"));
    CHECK_FALSE(rig.panel.lockActionButton("ws190b.tab")->isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws190b readOnlyWhenLocked shows the view read-only with the card on top",
                 "[ws190b][ws190b-locked]")
{
    PanelRig rig;
    FakeExtension fake;
    fake.state = ext::Availability::Locked;
    fake.readOnly = true;
    rig.mount(fake);
    rig.open();
    rig.panel.setTab("ws190b.tab");
    CHECK(rig.panel.lockCardShown("ws190b.tab")); // la tarjeta, encima
    auto* view = rig.panel.extensionView("ws190b.tab");
    REQUIRE(view != nullptr); // y la vista, debajo
    CHECK(fake.counters->created == 1);
    CHECK(view->isVisible());
    bool clicks = true, childClicks = true;
    view->getInterceptsMouseClicks(clicks, childClicks);
    CHECK_FALSE(clicks); // sólo lectura: no recibe toques
    CHECK_FALSE(childClicks);
    CHECK(view->getAlpha() < 1.0f); // atenuada
    CHECK(view->getY() > 0);        // debajo de la tarjeta
    CHECK(view->getHeight() == 100);
    // El botón de la tarjeta sigue funcionando.
    rig.panel.lockActionButton("ws190b.tab")->onClick();
    CHECK(fake.actions.size() == 1);
    // Al pasar a Available (la app lo decide al arrancar) la tarjeta se va y la vista queda operativa.
    fake.state = ext::Availability::Available;
    rig.mount(fake);
    rig.panel.setTab("ws190b.tab");
    CHECK_FALSE(rig.panel.lockCardShown("ws190b.tab"));
    auto* operative = rig.panel.extensionView("ws190b.tab");
    REQUIRE(operative != nullptr);
    CHECK(operative->getAlpha() == 1.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws190b Hidden does not appear anywhere", "[ws190b][ws190b-hidden]")
{
    auto fake = std::make_shared<FakeExtension>();
    fake->state = ext::Availability::Hidden;
    fake->detail = "No debe verse";
    // Panel de cortes
    {
        RackRig rig(only(fake));
        auto& panel = rig.rack->cutsPanel();
        CHECK_FALSE(panel.hasTabBar());
        CHECK(panel.tabIds() == std::vector<std::string>{"cortes"});
        CHECK(panel.tabButtonFor("ws190b.tab") == nullptr);
        auto& registry = rig.rack->extensions();
        CHECK(registry.cutsTabs().empty());
        CHECK(registry.layers().empty());
        CHECK(registry.settingsSections().empty());
        CHECK(registry.paletteCommands(true, false).empty());
        CHECK(registry.cutDetail(cutEntry(3)).empty());
        testing::NullExtensionContext context;
        CHECK_FALSE(registry.runPaletteCommand("ws190b.open", context)); // oculta: ni se ejecuta
        CHECK(fake->runs == 0);
    }
    // Ni attach ni ayuda
    CHECK(fake->attaches == 0);
    CHECK(fake->detaches == 0);
    CHECK(help::find("ws190b.tab") == nullptr);
    // Paleta de la ventana
    ShellRig shell(only(fake));
    shell.shell->openPalette();
    CHECK_FALSE(hasAction(shell.shell->palette().results(), PaletteAction::Extension));
}

TEST_CASE("ws190b Locked palette entry explains instead of running, unless it is read-only",
          "[ws190b][ws190b-locked][ws190b-palette]")
{
    FakeExtension fake;
    fake.state = ext::Availability::Locked;
    ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
    testing::NullExtensionContext context;
    CHECK(registry.paletteCommands(true, false).size() == 1); // atenuada pero ofrecida
    CHECK(registry.runPaletteCommand("ws190b.open", context));
    CHECK(fake.runs == 0); // no se ejecutó
    REQUIRE(context.notices.size() == 1);
    CHECK(context.notices.front().find("Función de BacklineDSP Pro") != std::string::npos);
    CHECK(context.notices.front().find("no tiene una licencia válida") != std::string::npos);
    // Con readOnlyWhenLocked sí se ejecuta (abre su vista en sólo lectura).
    fake.readOnly = true;
    CHECK(registry.runPaletteCommand("ws190b.open", context));
    CHECK(fake.runs == 1);
    CHECK(context.cutsTabs == std::vector<std::string>{"ws190b.tab"});
    CHECK_FALSE(registry.runPaletteCommand("no.existe", context));
}

// ---------------------------------------------------------------------------------------------------------------------
// El registro: capas y Ajustes (tipos y registro, sin pantalla), ids repetidos y ciclo de vida
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("ws190b the registry resolves layers and settings sections with their availability",
          "[ws190b][ws190b-registry]")
{
    FakeExtension fake;
    ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
    auto layers = registry.layers();
    REQUIRE(layers.size() == 1);
    CHECK(layers.front().contribution.id == "ws190b.layer");
    CHECK(layers.front().availability == ext::Availability::Available);
    fake.state = ext::Availability::Locked;
    fake.readOnly = true;
    auto sections = registry.settingsSections();
    REQUIRE(sections.size() == 1);
    CHECK(sections.front().availability == ext::Availability::Locked);
    CHECK(sections.front().contribution.readOnlyWhenLocked);
    CHECK(sections.front().lock.actionId == "ws190b.load");
    CHECK(sections.front().owner == &fake);
    fake.state = ext::Availability::Hidden;
    CHECK(registry.layers().empty());
    CHECK(registry.settingsSections().empty());
}

TEST_CASE("ws190b the registry rejects repeated extension ids and repeated contribution ids without breaking",
          "[ws190b][ws190b-registry]")
{
    auto first = std::make_shared<FakeExtension>("ws190b.igual");
    auto second = std::make_shared<FakeExtension>("ws190b.igual");
    auto third = std::make_shared<FakeExtension>("ws190b.tercera"); // misma pestaña y entrada que la primera
    ext::ExtensionRegistry registry({first, second, nullptr, third});
    CHECK(registry.extensions().size() == 2); // se queda la primera de cada id; la nula se ignora
    CHECK(registry.find("ws190b.igual") == first.get());
    CHECK(registry.rejected().size() == 2);
    CHECK(registry.cutsTabs().size() == 1); // la pestaña repetida de la tercera se rechaza
    CHECK(registry.paletteCommands(true, false).size() == 1);
    CHECK(registry.rejected().size() >= 4); // también anota las contribuciones repetidas
    CHECK(registry.cutsTabs().front().owner == first.get());
}

TEST_CASE("ws190b attach happens once and detach undoes it", "[ws190b][ws190b-registry]")
{
    FakeExtension fake;
    testing::NullExtensionContext context;
    ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&fake, [](ext::UiExtension*) {})});
    CHECK_FALSE(registry.attached());
    registry.attach(context);
    registry.attach(context); // idempotente
    CHECK(fake.attaches == 1);
    CHECK(fake.lastContext == &context);
    CHECK(registry.attached());
    registry.detach();
    registry.detach();
    CHECK(fake.detaches == 1);
    CHECK_FALSE(registry.attached());
}

// ---------------------------------------------------------------------------------------------------------------------
// Demostración de uso real: la extensión falsa en cada estado (`--success`-style: sale con -s en el log)
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws190b the fake extension in each state, through the Rack as the user would see it",
                 "[ws190b][ws190b-demo]")
{
    const struct
    {
        const char* name;
        ext::Availability state;
        bool readOnly;
        bool tabBar, viewCreated, lockCard;
        std::size_t paletteEntries;
        bool detail;
    } states[] = {{"Available", ext::Availability::Available, false, true, true, false, 1, true},
                  {"Locked", ext::Availability::Locked, false, true, false, true, 1, false},
                  {"Locked + readOnlyWhenLocked", ext::Availability::Locked, true, true, true, true, 1, false},
                  {"Hidden", ext::Availability::Hidden, false, false, false, false, 0, false}};
    for (const auto& st : states)
    {
        auto fake = std::make_shared<FakeExtension>();
        fake->state = st.state;
        fake->readOnly = st.readOnly;
        fake->detail = "Dato de la extensión";
        RackRig rig(only(fake));
        rig.tapCounter();
        auto& panel = rig.rack->cutsPanel();
        std::cout << "[ws190b demo] estado " << st.name << ": barra de pestañas=" << (panel.hasTabBar() ? "sí" : "no")
                  << ", pestañas=";
        for (const auto& id : panel.tabIds())
            std::cout << id << ' ';
        panel.setTab("ws190b.tab");
        std::cout << "\n  pestaña a la vista='" << panel.tabId()
                  << "' vista creada=" << (panel.extensionView("ws190b.tab") != nullptr ? "sí" : "no")
                  << " tarjeta de bloqueo=" << (panel.lockCardShown("ws190b.tab") ? "sí" : "no");
        if (panel.lockCardShown("ws190b.tab"))
            std::cout << "\n  tarjeta: " << panel.lockCardText("ws190b.tab").replace("\n", " | ").toStdString();
        if (auto* v = panel.extensionView("ws190b.tab"))
        {
            bool clicks = true, childClicks = true;
            v->getInterceptsMouseClicks(clicks, childClicks);
            std::cout << "\n  vista: alfa=" << v->getAlpha() << " recibe toques=" << (clicks ? "sí" : "no");
        }
        std::cout << "\n  entradas de paleta=" << rig.rack->extensions().paletteCommands(true, false).size()
                  << " detalle de corte='" << rig.rack->extensions().cutDetail(cutEntry(3)) << "'\n";
        // Lo que el usuario ve en cada estado, por el camino de producción (RackView -> ExtensionRegistry -> panel).
        INFO(st.name);
        CHECK(panel.hasTabBar() == st.tabBar);
        CHECK((panel.extensionView("ws190b.tab") != nullptr) == st.viewCreated);
        CHECK(panel.lockCardShown("ws190b.tab") == st.lockCard);
        CHECK(rig.rack->extensions().paletteCommands(true, false).size() == st.paletteEntries);
        CHECK(rig.rack->extensions().cutDetail(cutEntry(3)).empty() == !st.detail);
        if (st.state == ext::Availability::Locked)
        {
            REQUIRE(panel.lockActionButton("ws190b.tab") != nullptr);
            panel.lockActionButton("ws190b.tab")->onClick();
            REQUIRE(fake->actions.size() == 1);
            CHECK(fake->actions.front() == "ws190b.load");
        }
        if (auto* v = panel.extensionView("ws190b.tab"))
        {
            bool clicks = true, childClicks = true;
            v->getInterceptsMouseClicks(clicks, childClicks);
            CHECK(clicks == (st.state == ext::Availability::Available));
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// El camino de producción (RackView::refreshExtensions) con la extensión falsa en cada estado
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws190b Rack Locked shows the LockInfo card from the production path",
                 "[ws190b][ws190b-locked][ws190b-rack]")
{
    auto fake = std::make_shared<FakeExtension>();
    fake->state = ext::Availability::Locked;
    RackRig rig(only(fake));
    rig.tapCounter();
    auto& panel = rig.rack->cutsPanel();
    REQUIRE(panel.hasTabBar());
    CHECK(panel.tabButtonFor("ws190b.tab")->getAlpha() < 1.0f);
    panel.setTab("ws190b.tab");
    REQUIRE(panel.tabId() == "ws190b.tab");
    CHECK(panel.lockCardShown("ws190b.tab"));
    const auto text = panel.lockCardText("ws190b.tab");
    CHECK(text.contains("Función de BacklineDSP Pro"));
    CHECK(text.contains("no tiene una licencia válida"));
    CHECK(text.contains("Cargar licencia"));
    CHECK(panel.extensionView("ws190b.tab") == nullptr);
    CHECK(fake->counters->created == 0);
    panel.lockActionButton("ws190b.tab")->onClick();
    REQUIRE(fake->actions.size() == 1);
    CHECK(fake->actions.front() == "ws190b.load");
    CHECK(fake->lastContext != nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws190b Rack readOnlyWhenLocked shows the view read-only under the card",
                 "[ws190b][ws190b-locked][ws190b-rack]")
{
    auto fake = std::make_shared<FakeExtension>();
    fake->state = ext::Availability::Locked;
    fake->readOnly = true;
    RackRig rig(only(fake));
    rig.tapCounter();
    auto& panel = rig.rack->cutsPanel();
    panel.setTab("ws190b.tab");
    CHECK(panel.lockCardShown("ws190b.tab"));
    auto* view = panel.extensionView("ws190b.tab");
    REQUIRE(view != nullptr);
    bool clicks = true, childClicks = true;
    view->getInterceptsMouseClicks(clicks, childClicks);
    CHECK_FALSE(clicks);
    CHECK(view->getAlpha() < 1.0f);
    panel.lockActionButton("ws190b.tab")->onClick();
    CHECK(fake->actions.size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws190b Rack Hidden gives neither tab nor palette entry from the production path",
                 "[ws190b][ws190b-hidden][ws190b-rack]")
{
    auto fake = std::make_shared<FakeExtension>();
    fake->state = ext::Availability::Hidden;
    {
        RackRig rig(only(fake));
        CHECK_FALSE(rig.rack->cutsPanel().hasTabBar());
        CHECK(rig.rack->cutsPanel().tabButtonFor("ws190b.tab") == nullptr);
    }
    ShellRig shell(only(fake));
    shell.shell->openPalette();
    CHECK_FALSE(hasAction(shell.shell->palette().results(), PaletteAction::Extension));
    // WS-253 (a), ronda 4 (N7 = Q): en la ventana el panel lleva SIEMPRE las dos partes «Avisos» e «Historial de
    // cortes» (barra de pestañas); lo que no debe haber es la pestaña de la extensión oculta.
    CHECK(shell.shell->rack().cutsPanel().tabIds() == std::vector<std::string>{"avisos", "cortes"});
    CHECK(shell.shell->rack().cutsPanel().tabButtonFor("ws190b.tab") == nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws190b Rack cutDetail appears in the history only while the extension is Available",
                 "[ws190b][ws190b-cutdetail][ws190b-rack]")
{
    const auto extensionTexts = [](RackRig& rig)
    {
        auto& panel = rig.rack->cutsPanel();
        panel.tickOnce(); // relee el detalle
        std::vector<std::string> texts;
        for (const auto& row : panel.historyRows())
            texts.push_back(row.extension);
        return texts;
    };
    const auto allEmpty = [](const std::vector<std::string>& texts)
    { return std::all_of(texts.begin(), texts.end(), [](const std::string& t) { return t.empty(); }); };
    auto fake = std::make_shared<FakeExtension>();
    fake->detail = "Dato de la extensión del corte";
    RackRig rig(only(fake));
    rig.tapCounter();
    rig.rack->cutsPanel().setFilter(cuts::HistoryFilter::All);
    auto texts = extensionTexts(rig);
    CHECK(std::count(texts.begin(), texts.end(), std::string("Dato de la extensión del corte 2")) == 1);
    CHECK(std::count(texts.begin(), texts.end(), std::string("Dato de la extensión del corte 3")) == 1);
    fake->state = ext::Availability::Locked;
    CHECK(allEmpty(extensionTexts(rig)));
    fake->state = ext::Availability::Hidden;
    CHECK(allEmpty(extensionTexts(rig)));
    RackRig bare; // sin extensión alguna tampoco hay nada
    bare.tapCounter();
    bare.rack->cutsPanel().setFilter(cuts::HistoryFilter::All);
    CHECK(allEmpty(extensionTexts(bare)));
}
