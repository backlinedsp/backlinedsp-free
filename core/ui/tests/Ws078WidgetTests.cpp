// WS-078: biblioteca como cajón sobre el motor simulado (MockEngine). Cubre el cajón dentro del RackView (ancho, el
// Rack sigue visible, Esc), las tarjetas (virtualizadas, miniatura de catálogo pedida una vez por tipo, «excede»), la
// vista previa en línea (claves, «Añadir a: n · Nombre», modo elegir, presupuesto), los filtros compactos con «Filtros
// (n)», el arrastre hacia las tiras (por la API de destino de JUCE: DragAndDropTarget::itemDragMove / itemDropped con
// SourceDetails construidos en código, nunca entrada del sistema), los gestos de la tarjeta con MouseEvent construidos
// en código y la auditoría de solapes a tres tamaños de texto, dos densidades y dos anchos. Sin ventanas reales.
// Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// Restablece el tamaño de texto al salir, pase lo que pase en la prueba.
struct TextScaleGuard
{
    TextScaleGuard() : saved(currentTextScale())
    {
    }
    ~TextScaleGuard()
    {
        setCurrentTextScale(saved);
    }
    TextScale saved;
};

std::unique_ptr<MockEngine> loadEngine(MockScenario scenario, EditionLimits limits)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    INFO(error);
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error));
    return engine;
}

EditionLimits unlimited()
{
    EditionLimits limits;
    limits.pluginInstances = EditionLimits::kUnlimited;
    return limits;
}

/// La biblioteca sola (sin RackView), con el tamaño de un cajón.
struct Drawer
{
    explicit Drawer(Density d = Density::Normal, int width = 480, int height = 640, ThemeMode mode = ThemeMode::Dark,
                    EditionLimits limits = unlimited())
        : engine(loadEngine(MockScenario::FixtureOnly, limits)), view(*engine, *engine, prefs)
    {
        view.setStyle(Theme(mode), d);
        view.setSize(width, height);
        engine->setLibraryListener([this] { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String& text)
        {
            last = r;
            if (text.isNotEmpty())
                okText = text;
        };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.onPicked = [this] { picked = true; };
        view.refresh();
    }
    ~Drawer()
    {
        engine->setLibraryListener({});
    }
    int rowOf(const std::string& name) const
    {
        for (int i = 0; i < view.rowCount(); ++i)
            if (const auto* p = view.rowPlugin(i); p != nullptr && p->ref.name == name)
                return i;
        return -1;
    }
    int plugins() const
    {
        return engine->state().usage.pluginInstances.used;
    }
    std::unique_ptr<MockEngine> engine;
    LibraryPrefs prefs;
    PluginLibraryView view;
    CommandResult last = CommandResult::Ok;
    juce::String okText, status;
    bool picked = false;
};

/// El Rack completo con la biblioteca conectada, para el cajón y el arrastre a las tiras.
struct Rig
{
    explicit Rig(Density density = Density::Normal, EditionLimits limits = unlimited(), int width = 1366,
                 int height = 768)
        : engine(loadEngine(MockScenario::Demo, limits)), view(*engine, {density, ThemeMode::Dark, false})
    {
        view.setPluginLibrary(engine.get(), {});
        view.setSize(width, height);
    }
    CardZone& zone(int index)
    {
        return view.column(index)->cards();
    }
    ChannelId channelId(int index)
    {
        return engine->state().channels[static_cast<std::size_t>(index)].id;
    }
    std::vector<std::string> labels(int index) const
    {
        std::vector<std::string> out;
        for (const auto& s : engine->state().channels[static_cast<std::size_t>(index)].slots)
            out.push_back(s.label);
        return out;
    }
    int totalPlugins() const
    {
        int n = 0;
        for (const auto& c : engine->state().channels)
            n += static_cast<int>(c.slots.size());
        return n;
    }
    std::unique_ptr<MockEngine> engine;
    RackView view;
};

juce::DragAndDropTarget::SourceDetails fromLibrary(PluginLibraryView& library, int row, juce::Point<int> where)
{
    return {library.dragDescriptionFor(row), nullptr, where};
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos, juce::Point<int> down, bool touch = false)
{
    (void)touch;
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now,
                            down.toFloat(), now, 1, true);
}

void pump(int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}

void click(WsButton& b)
{
    REQUIRE(b.onClick);
    b.onClick();
}

constexpr const char* kSlow = "Afinador Vocal"; // 2048 muestras a 48 kHz (42,7 ms)
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// El cajón dentro del Rack
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws078 widget: the library opens as a drawer on the right and the rack stays visible",
                 "[ws078][widget][drawer]")
{
    Rig rig;
    REQUIRE(rig.view.rackVisible());
    std::vector<juce::Rectangle<int>> before;
    for (int i = 0; i < rig.view.columnCount(); ++i)
        before.push_back(rig.view.column(i)->getBounds());

    rig.view.showPlugins(true);
    REQUIRE(rig.view.pluginsVisible());
    CHECK(rig.view.currentView() == RackView::MainView::Plugins);
    CHECK(rig.view.rackVisible()); // el Rack sigue detrás del cajón
    const auto bounds = rig.view.pluginsView()->getBounds();
    CHECK(bounds == rig.view.drawerBounds());
    CHECK(bounds.getRight() == rig.view.getWidth());
    CHECK(bounds.getWidth() == libraryDrawerWidth(1366, false));
    CHECK(bounds.getY() == rig.view.modeBar().getBottom()); // bajo la franja de modos (WS-114 b), que queda visible
    CHECK(bounds.getBottom() == rig.view.getHeight());
    for (int i = 0; i < rig.view.columnCount(); ++i) // las tiras no se recolocan
        CHECK(rig.view.column(i)->getBounds() == before[static_cast<std::size_t>(i)]);

    rig.view.showPlugins(false);
    CHECK_FALSE(rig.view.pluginsVisible());
    CHECK(rig.view.rackVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: the drawer is wider in Touch and Escape closes it",
                 "[ws078][widget][drawer]")
{
    Rig rig(Density::Touch);
    rig.view.showPlugins(true);
    CHECK(rig.view.pluginsView()->getWidth() == libraryDrawerWidth(1366, true));
    CHECK(rig.view.pluginsView()->getWidth() > libraryDrawerWidth(1366, false));

    CHECK(rig.view.pluginsView()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(rig.view.pluginsVisible());
    CHECK(rig.view.rackVisible());

    // Snapshots sigue siendo una vista completa: abrirla cierra el cajón y tapa el Rack.
    rig.view.showPlugins(true);
    rig.view.showSnapshots(true);
    CHECK_FALSE(rig.view.pluginsVisible());
    CHECK_FALSE(rig.view.rackVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: opening from a strip keeps pick mode and the strips accept the drop",
                 "[ws078][widget][drawer]")
{
    Rig rig;
    rig.view.column(1)->addZone().onClick();
    REQUIRE(rig.view.pluginsVisible());
    REQUIRE(rig.view.pluginsView()->pickTarget().has_value());
    CHECK(rig.view.pluginsView()->pickTarget()->channel == rig.channelId(1));
    CHECK(rig.view.rackVisible());
    // Con la biblioteca abierta, soltar en una tira visible sigue valiendo.
    auto& zone = rig.zone(0);
    auto details = fromLibrary(*rig.view.pluginsView(), 0, {10, 100000});
    CHECK(zone.isInterestedInDragSource(details));
}

// ---------------------------------------------------------------------------------------------------------------------
// Tarjetas
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws078 widget: only the visible cards exist and scrolling realizes the next ones",
                 "[ws078][widget][cards]")
{
    Drawer s(Density::Normal, 480, 420);
    const int rows = s.view.rowCount();
    REQUIRE(rows > 8);
    CHECK(s.view.realizedCardCount() < rows);
    CHECK(s.view.cardAt(0) != nullptr);
    CHECK(s.view.cardAt(rows - 1) == nullptr);
    CHECK(s.view.listContent().getWidth() <= s.view.listViewport().getMaximumVisibleWidth()); // sin scroll horizontal
    s.view.scrollListTo(rows - 1);
    CHECK(s.view.cardAt(rows - 1) != nullptr);
    CHECK(s.view.cardAt(0) == nullptr);
    CHECK(s.view.cardAt(rows - 1)->getHeight() == s.view.rowHeight());
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: the catalog thumbnail is asked once per plugin type and shown in the card",
                 "[ws078][widget][cards][thumbnail]")
{
    Drawer s;
    const auto ref0 = s.view.rowPlugin(0)->ref;
    const auto ref1 = s.view.rowPlugin(1)->ref;
    REQUIRE(s.view.cardAt(0) != nullptr);
    CHECK_FALSE(s.view.cardAt(0)->model().thumbnail.isValid()); // sin imagen publicada: glifo
    CHECK(s.engine->catalogThumbnailRequestCount() == 0);       // y no se pide nada

    s.engine->setCatalogThumbnail(ref0, true);
    CHECK(s.engine->catalogThumbnailRequestsFor(ref0) == 1);
    CHECK(s.view.cardAt(0)->model().thumbnail.isValid());
    // Repintar, refrescar y desplazarse no repiten la petición.
    for (int i = 0; i < 3; ++i)
    {
        s.view.refresh();
        s.view.scrollListTo(s.view.rowCount() - 1);
        s.view.scrollListTo(0);
    }
    CHECK(s.engine->catalogThumbnailRequestsFor(ref0) == 1);
    CHECK(s.engine->catalogThumbnailRequestsFor(ref1) == 0);
    CHECK(s.engine->catalogThumbnailRequestCount() == 1);

    // Una imagen nueva (otra revisión) sí se vuelve a pedir, una sola vez.
    s.engine->setCatalogThumbnail(ref0, true);
    CHECK(s.engine->catalogThumbnailRequestsFor(ref0) == 2);
    s.view.refresh();
    CHECK(s.engine->catalogThumbnailRequestsFor(ref0) == 2);
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: with Thumbnails off the cards show the glyph and nothing is requested",
                 "[ws078][widget][cards][thumbnail]")
{
    Drawer s;
    const auto ref = s.view.rowPlugin(0)->ref;
    s.view.setShowThumbnails(false);
    s.engine->setCatalogThumbnail(ref, true);
    CHECK(s.engine->catalogThumbnailRequestCount() == 0);
    CHECK_FALSE(s.view.cardAt(0)->model().thumbnail.isValid());
    s.view.setShowThumbnails(true); // al activarla, la visible se pide y se enseña
    CHECK(s.engine->catalogThumbnailRequestsFor(ref) == 1);
    CHECK(s.view.cardAt(0)->model().thumbnail.isValid());
    // Con imagen, la caja de identidad es la miniatura 4:3 (más ancha que el glifo).
    CHECK(s.view.cardAt(0)->layout().thumbnail);
    CHECK(s.view.cardAt(0)->layout().box.getWidth() > s.view.cardAt(1)->layout().box.getWidth());
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: a card says exceeds only when its latency passes the budget",
                 "[ws078][widget][cards]")
{
    Drawer s;
    REQUIRE(s.engine->setLatencyBudgetMs(5.0f) == CommandResult::Ok);
    s.view.refresh();
    const int slow = s.rowOf(kSlow);
    REQUIRE(slow >= 0);
    s.view.scrollListTo(slow);
    REQUIRE(s.view.cardAt(slow) != nullptr);
    CHECK(s.view.cardAt(slow)->model().exceeds);
    CHECK(s.view.cardAt(slow)->model().latencyMs > 40.0);
    int exceeding = 0;
    for (int i = 0; i < s.view.rowCount(); ++i)
        if (const auto* p = s.view.rowPlugin(i); p != nullptr && latencyExceedsBudget(*p, 5.0f))
            ++exceeding;
    CHECK(exceeding >= 1);
    REQUIRE(s.engine->setLatencyBudgetMs(0.0f) == CommandResult::Ok); // sin presupuesto no se excede nada
    s.view.refresh();
    s.view.scrollListTo(slow);
    CHECK_FALSE(s.view.cardAt(slow)->model().exceeds);
}

// ---------------------------------------------------------------------------------------------------------------------
// Vista previa en línea
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws078 widget: selecting unfolds the preview with keys, latency and one Add to button per channel",
                 "[ws078][widget][preview]")
{
    Drawer s;
    CHECK(s.view.previewBounds().isEmpty());
    s.view.selectRow(2);
    REQUIRE_FALSE(s.view.previewBounds().isEmpty());
    CHECK(s.view.previewKeys().source == KeyChips::Source::None);            // sin perfil
    CHECK(s.view.previewBounds().getY() >= s.view.rowBounds(2).getBottom()); // bajo su tarjeta
    CHECK(s.view.addToButtonCount() == static_cast<int>(s.engine->state().channels.size()));
    for (int i = 0; i < s.view.addToButtonCount(); ++i)
    {
        const auto* b = s.view.addToButton(i);
        REQUIRE(b != nullptr);
        CHECK(b->isVisible());
        CHECK(s.view.previewBounds().contains(b->getBounds()));
        CHECK(b->getHeight() >= 44);
    }
    CHECK_FALSE(s.view.chooseButton().isVisible()); // en explorar sólo «Añadir a»
    CHECK(s.view.cardAt(2)->model().selected);

    // Volver a tocar la tarjeta pliega la vista previa.
    s.view.cardAt(2)->onSelect();
    CHECK(s.view.selectedRow() == -1);
    CHECK(s.view.previewBounds().isEmpty());
    CHECK_FALSE(s.view.addToButton(0)->isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: the preview shows the saved key profile of the plugin type",
                 "[ws078][widget][preview]")
{
    Drawer s;
    const auto ref = s.view.rowPlugin(3)->ref;
    s.prefs.setKeyParams(keyOf(ref), {ParamId{11}, ParamId{12}});
    s.view.selectRow(3);
    CHECK(s.view.previewKeys().source == KeyChips::Source::Profile);
    CHECK(s.view.previewKeys().labels.size() == 2);
    const auto withProfile = s.view.previewBounds().getHeight();
    s.view.selectRow(4); // otro plugin, sin perfil
    CHECK(s.view.previewKeys().source == KeyChips::Source::None);
    CHECK(s.view.previewKeys().labels.empty());
    CHECK(s.view.previewBounds().getHeight() > 0);
    CHECK(withProfile > 0);
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: Add to a channel loads the plugin at the end of that chain",
                 "[ws078][widget][preview][add]")
{
    Drawer s;
    s.view.selectRow(0);
    const auto name = std::string(s.view.selectedPlugin()->ref.name);
    const auto before = s.engine->state().channels[1].slots.size();
    const auto otherBefore = s.engine->state().channels[0].slots.size();
    click(*s.view.addToButton(1));
    CHECK(s.last == CommandResult::Ok);
    REQUIRE(s.engine->state().channels[1].slots.size() == before + 1);
    CHECK(s.engine->state().channels[1].slots.back().label == name);
    CHECK(s.engine->state().channels[0].slots.size() == otherBefore);
    CHECK_FALSE(s.picked); // explorar no vuelve al Rack
    CHECK(s.okText.contains(juce::String::fromUTF8("añadido a Canal 2")));
    CHECK(s.view.browseChannel() == ChannelId{2});
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: pick mode shows a single Choose button and no per-channel buttons",
                 "[ws078][widget][preview][pick]")
{
    Drawer s;
    s.view.setPickTarget(PluginLibraryView::PickTarget{ChannelId{1}, 1});
    s.view.selectRow(3);
    CHECK(s.view.chooseButton().isVisible());
    CHECK(s.view.chooseButton().text() == "Elegir");
    for (int i = 0; i < s.view.addToButtonCount(); ++i)
        CHECK_FALSE(s.view.addToButton(i)->isVisible());
    CHECK(s.view.previewBounds().contains(s.view.chooseButton().getBounds()));
    const auto name = std::string(s.view.selectedPlugin()->ref.name);
    const auto before = s.engine->state().channels[0].slots.size();
    click(s.view.chooseButton());
    CHECK(s.picked);
    REQUIRE(s.engine->state().channels[0].slots.size() == before + 1);
    CHECK(s.engine->state().channels[0].slots[1].label == name);

    // Sustituir: el mismo botón con otro rótulo.
    const auto victim = s.engine->state().channels[0].slots[0].id;
    s.view.setPickTarget(PluginLibraryView::PickTarget{ChannelId{1}, 0, victim});
    s.view.selectRow(5);
    CHECK(s.view.chooseButton().text() == "Reemplazar");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws078 widget: over the budget the first tap asks, the same button confirms and Cancel drops it",
                 "[ws078][widget][preview][budget]")
{
    Drawer s;
    REQUIRE(s.engine->setLatencyBudgetMs(1.0f) == CommandResult::Ok);
    s.view.refresh();
    s.view.selectRow(s.rowOf(kSlow));
    REQUIRE(s.view.selectedPlugin() != nullptr);
    const int before = s.plugins();

    click(*s.view.addToButton(0));
    CHECK(s.view.confirmingInsert());
    CHECK(s.plugins() == before);
    CHECK(s.view.cancelInsertButton().isVisible());
    CHECK(s.view.chooseButton().isVisible());
    CHECK(s.view.chooseButton().text().contains("de todos modos"));
    CHECK(s.view.cancelInsertButton().getBottom() <= s.view.chooseButton().getY()); // apilados
    CHECK(s.view.addToButton(0)->isSelected());                                     // el canal que espera confirmar

    click(s.view.cancelInsertButton());
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK_FALSE(s.view.chooseButton().isVisible());
    CHECK(s.plugins() == before);

    click(*s.view.addToButton(0));
    REQUIRE(s.view.confirmingInsert());
    click(*s.view.addToButton(1)); // otro canal: otra cuenta, vuelve a pedir
    CHECK(s.view.confirmingInsert());
    CHECK(s.plugins() == before);
    click(*s.view.addToButton(1)); // el mismo otra vez: confirma
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK(s.plugins() == before + 1);
    CHECK(s.last == CommandResult::Ok);
}

// ---------------------------------------------------------------------------------------------------------------------
// Filtros compactos
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws078 widget: chips that do not fit overflow to Filters (n) and the panel opens in the drawer",
                 "[ws078][widget][filters]")
{
    Drawer huge(Density::Normal, 3000, 640);
    CHECK(huge.view.compactChipCount() > 0);
    CHECK(huge.view.compactChipsVisible() == huge.view.compactChipCount()); // con sitio de sobra caben todos

    Drawer s(Density::Normal, 360, 640);
    const int total = s.view.compactChipCount();
    REQUIRE(total > 3);
    Drawer wide(Density::Normal, 1100, 640);
    CHECK(wide.view.compactChipsVisible() > s.view.compactChipsVisible()); // más ancho, más chips
    CHECK(s.view.compactChipsVisible() < total);                           // desbordamiento
    CHECK(s.view.compactChipsVisible() >= 1);
    CHECK(s.view.filtersButton().text() == "Filtros");
    for (int i = 0; i < total; ++i)
        CHECK(s.view.compactChip(i)->getHeight() >= 44); // alto de control
    for (int i = 0; i < s.view.compactChipsVisible(); ++i)
        CHECK(s.view.compactChip(i)->isVisible());
    for (int i = s.view.compactChipsVisible(); i < total; ++i)
        CHECK_FALSE(s.view.compactChip(i)->isVisible());

    // Un filtro que sólo está en el panel (Recientes) se cuenta en el botón.
    click(*s.view.chipByText("Recientes"));
    CHECK(s.view.filtersButton().text() == "Filtros (1)");
    s.view.toggleFavoritesFilter();
    CHECK(s.view.filtersButton().text() == "Filtros (2)");
    s.view.clearFilters();
    CHECK(s.view.filtersButton().text() == "Filtros");

    const int listY = s.view.listViewport().getY();
    click(s.view.filtersButton());
    CHECK(s.view.filtersOpen());
    CHECK(s.view.listViewport().getY() > listY); // el panel se despliega dentro del cajón, sobre la lista
    CHECK(s.view.listViewport().getBottom() <= s.view.footerBounds().getY());
    click(s.view.filtersButton());
    CHECK_FALSE(s.view.filtersOpen());
    CHECK(s.view.listViewport().getY() == listY);
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: compact chips and panel chips filter the same way and stay in sync",
                 "[ws078][widget][filters]")
{
    Drawer s;
    WsButton* latency = nullptr;
    for (int i = 0; i < s.view.compactChipCount(); ++i)
        if (s.view.compactChip(i)->text().contains("3,0 ms"))
            latency = s.view.compactChip(i);
    REQUIRE(latency != nullptr);
    const int total = s.view.rowCount();
    click(*latency);
    REQUIRE(s.view.filter().maxLatencyMs.has_value());
    CHECK(*s.view.filter().maxLatencyMs == 3.0);
    CHECK(s.view.rowCount() < total);
    CHECK(latency->isSelected());
    CHECK(s.view.chipByText(juce::String::fromUTF8("≤ 3,0 ms"))->isSelected()); // el chip del panel también
    click(*latency);
    CHECK(s.view.rowCount() == total);
    CHECK_FALSE(latency->isSelected());
}

// ---------------------------------------------------------------------------------------------------------------------
// Arrastrar a la tira
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws078 widget: dragging a library card over a strip draws the insertion line in the gap",
                 "[ws078][widget][drag]")
{
    Rig rig;
    rig.view.showPlugins(true);
    auto& library = *rig.view.pluginsView();
    auto& zone = rig.zone(1);
    REQUIRE(zone.cardSpans().size() >= 2);
    const auto spans = zone.cardSpans();
    std::vector<std::pair<std::string, bool>> hints;
    rig.view.column(1)->onDropHint = [&](const std::string& t, bool ok) { hints.emplace_back(t, ok); };

    const auto details = fromLibrary(library, 0, {10, spans[0].bottom});
    REQUIRE(zone.isInterestedInDragSource(details));
    zone.itemDragMove(details);
    CHECK(zone.dropPreviewTarget().kind == DropKind::Gap);
    CHECK(zone.dropPreviewTarget().index == 1);
    CHECK(zone.dropPreviewDecision().valid);
    CHECK(zone.dropPreviewDecision().action == DropAction::Add);
    REQUIRE_FALSE(hints.empty());
    CHECK(hints.back() == std::make_pair(std::string("Añadir aquí"), true));
    zone.itemDragExit(details);
    CHECK(zone.dropPreviewTarget().kind == DropKind::None);
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: dropping a library card in a gap adds it at that position",
                 "[ws078][widget][drag][add]")
{
    Rig rig;
    rig.view.showPlugins(true);
    auto& library = *rig.view.pluginsView();
    auto& zone = rig.zone(1);
    const auto before = rig.labels(1);
    const auto name = std::string(library.rowPlugin(2)->ref.name);
    const int total = rig.totalPlugins();
    const auto spans = zone.cardSpans();
    REQUIRE(spans.size() >= 1);

    zone.itemDropped(fromLibrary(library, 2, {10, spans[0].bottom})); // hueco 1, tras la primera
    const auto after = rig.labels(1);
    REQUIRE(after.size() == before.size() + 1);
    CHECK(after[1] == name);
    CHECK(after[0] == before[0]);
    CHECK(rig.totalPlugins() == total + 1);
    // Añadir desde la biblioteca no entra en la pila de deshacer del Rack.
    CHECK_FALSE(rig.view.hasUndo());
    // Los recientes lo anotan.
    CHECK(rig.view.libraryPrefs()->recentRank(keyOf(library.rowPlugin(2)->ref)) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: dropping below the cards or on the strip adds at the end of the chain",
                 "[ws078][widget][drag][add]")
{
    Rig rig;
    rig.view.showPlugins(true);
    auto& library = *rig.view.pluginsView();
    const auto before = rig.labels(2);
    const auto name = std::string(library.rowPlugin(1)->ref.name);
    rig.zone(2).itemDropped(fromLibrary(library, 1, {10, 100000})); // bajo la última tarjeta o bajo «+N»
    auto after = rig.labels(2);
    REQUIRE(after.size() == before.size() + 1);
    CHECK(after.back() == name);

    // La zona de la tira fuera de las tarjetas (ChannelColumn) también lo acepta: al final.
    const auto name2 = std::string(library.rowPlugin(4)->ref.name);
    const auto details = fromLibrary(library, 4, {10, 10});
    REQUIRE(rig.view.column(0)->isInterestedInDragSource(details));
    const auto before0 = rig.labels(0);
    rig.view.column(0)->itemDropped(details);
    after = rig.labels(0);
    REQUIRE(after.size() == before0.size() + 1);
    CHECK(after.back() == name2);
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: dropping onto a card asks for confirmation and then replaces it",
                 "[ws078][widget][drag][replace]")
{
    Rig rig;
    rig.view.showPlugins(true);
    auto& library = *rig.view.pluginsView();
    auto& zone = rig.zone(1);
    const auto before = rig.labels(1);
    const auto spans = zone.cardSpans();
    REQUIRE(spans.size() >= 2);
    const auto name = std::string(library.rowPlugin(6)->ref.name);
    const int total = rig.totalPlugins();

    const auto details = fromLibrary(library, 6, {10, (spans[1].top + spans[1].bottom) / 2});
    zone.itemDragMove(details);
    CHECK(zone.dropPreviewTarget().kind == DropKind::Card);
    CHECK(zone.dropPreviewDecision().action == DropAction::Replace);
    CHECK(zone.dropPreviewDecision().hint == "Reemplazar");
    zone.itemDropped(details);
    REQUIRE(rig.view.dropPanelOpen()); // «¿Sustituir X por Y?»
    CHECK(rig.labels(1) == before);    // todavía no cambió nada
    CHECK(rig.view.chooseDropEntry("replace"));
    const auto after = rig.labels(1);
    REQUIRE(after.size() == before.size());
    CHECK(after[1] == name);
    CHECK(after[0] == before[0]);
    CHECK(rig.totalPlugins() == total);
    CHECK_FALSE(rig.view.hasUndo()); // reemplazar no se deshace, como desde el rack
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: the edition limit, SHOW and the budget refuse the drop with a reason",
                 "[ws078][widget][drag][blocked]")
{
    // Límite de Free: con el cupo lleno ya no se añade.
    {
        Rig rig(Density::Normal, kReferenceLimits);
        rig.view.showPlugins(true);
        auto& library = *rig.view.pluginsView();
        while (rig.engine->state().usage.pluginInstances.used < rig.engine->state().usage.pluginInstances.max)
            REQUIRE(rig.engine->addPlugin(rig.channelId(3), library.rowPlugin(0)->ref, 0) == CommandResult::Ok);
        std::string reason;
        rig.view.column(2)->onDropRejected = [&](const std::string& r) { reason = r; };
        const int total = rig.totalPlugins();
        rig.zone(2).itemDropped(fromLibrary(library, 1, {10, 100000}));
        CHECK(rig.totalPlugins() == total);
        CHECK(reason.find("Límite de la edición") == 0);
        // Reemplazar no aumenta el número de plugins: sí se puede (con confirmación).
        const auto spans = rig.zone(2).cardSpans();
        REQUIRE_FALSE(spans.empty());
        rig.zone(2).itemDropped(fromLibrary(library, 1, {10, (spans[0].top + spans[0].bottom) / 2}));
        CHECK(rig.view.dropPanelOpen());
    }
    // SHOW: ni añadir ni reemplazar.
    {
        Rig rig;
        rig.view.showPlugins(true);
        auto& library = *rig.view.pluginsView();
        REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
        std::string reason;
        rig.view.column(1)->onDropRejected = [&](const std::string& r) { reason = r; };
        const int total = rig.totalPlugins();
        rig.zone(1).itemDropped(fromLibrary(library, 1, {10, 100000}));
        CHECK(rig.totalPlugins() == total);
        CHECK(reason.find("SHOW") == 0);
        CHECK_FALSE(rig.zone(1).evaluateLibraryDrop({library.rowPlugin(1)->ref, 0}, {DropKind::Card, 0}).valid);
    }
    // Presupuesto de latencia: el plugin lento se rechaza con el motivo y el rápido entra.
    {
        Rig rig;
        rig.view.showPlugins(true);
        auto& library = *rig.view.pluginsView();
        REQUIRE(rig.engine->setLatencyBudgetMs(1.0f) == CommandResult::Ok);
        library.refresh();
        int slow = -1;
        for (int i = 0; i < library.rowCount(); ++i)
            if (library.rowPlugin(i)->ref.name == kSlow)
                slow = i;
        REQUIRE(slow >= 0);
        std::string reason;
        rig.view.column(1)->onDropRejected = [&](const std::string& r) { reason = r; };
        const int total = rig.totalPlugins();
        rig.zone(1).itemDropped(fromLibrary(library, slow, {10, 100000}));
        CHECK(rig.totalPlugins() == total);
        CHECK(reason.find("presupuesto") != std::string::npos);
        CHECK(reason.find("biblioteca") != std::string::npos); // dice cómo confirmarlo
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws078 widget: a library drag is also accepted by the rack drags' own targets and ignored elsewhere",
                 "[ws078][widget][drag]")
{
    Rig rig;
    rig.view.showPlugins(true);
    auto& library = *rig.view.pluginsView();
    CHECK(CardZone::isAcceptedDrag(library.dragDescriptionFor(0)));
    CHECK(CardZone::isAcceptedDrag(CardZone::dragDescription(PluginId{1}, ChannelId{1})));
    CHECK_FALSE(CardZone::isAcceptedDrag(juce::var("otra cosa")));
    LibraryDragInfo info;
    REQUIRE(CardZone::parseLibraryDescription(library.dragDescriptionFor(3), info));
    CHECK(info.ref.uid == library.rowPlugin(3)->ref.uid);
    CHECK(info.ref.name == library.rowPlugin(3)->ref.name);
    CHECK(info.ref.format == library.rowPlugin(3)->ref.format);
    CHECK(info.latencySamples48k == library.rowPlugin(3)->latencySamples48k);
    CHECK_FALSE(CardZone::parseLibraryDescription(juce::var("wsplugin:1:1"), info));
    CHECK(library.dragDescriptionFor(100000).isVoid());
}

// ---------------------------------------------------------------------------------------------------------------------
// Gestos de la tarjeta
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws078 widget: with the mouse a card starts a drag after 8 px and a tap selects",
                 "[ws078][widget][gesture]")
{
    LibraryCard card;
    card.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    card.setSize(420, card.metrics().cardFull);
    int selected = 0, dragged = 0, favourites = 0;
    card.onSelect = [&] { ++selected; };
    card.onDragStart = [&](const juce::MouseEvent&) { ++dragged; };
    card.onToggleFavorite = [&] { ++favourites; };

    card.mouseDown(mouseAt(card, {40, 20}, {40, 20}));
    card.mouseDrag(mouseAt(card, {44, 20}, {40, 20})); // 4 px: todavía no
    CHECK(dragged == 0);
    card.mouseDrag(mouseAt(card, {60, 20}, {40, 20})); // 20 px
    CHECK(dragged == 1);
    card.mouseUp(mouseAt(card, {60, 20}, {40, 20}));
    CHECK(selected == 0); // arrastrar no selecciona

    card.mouseDown(mouseAt(card, {40, 20}, {40, 20}));
    card.mouseUp(mouseAt(card, {40, 20}, {40, 20}));
    CHECK(selected == 1);

    const auto star = card.layout().star.getCentre();
    card.mouseDown(mouseAt(card, star, star));
    card.mouseDrag(mouseAt(card, {star.x - 30, star.y}, star)); // la estrella no arrastra
    card.mouseUp(mouseAt(card, star, star));
    CHECK(dragged == 1);
    CHECK(favourites == 1);
    CHECK(card.layout().star.getWidth() >= 44);
}

TEST_CASE_METHOD(JuceFixture, "ws078 widget: in Touch the drag needs 300 ms of press and SHOW blocks it",
                 "[ws078][widget][gesture][touch]")
{
    LibraryCard card;
    card.setStyle(ThemeMode::Dark, Density::Touch, TextScale::Normal);
    card.setSize(420, card.metrics().cardFull);
    int dragged = 0, blocked = 0;
    card.onDragStart = [&](const juce::MouseEvent&) { ++dragged; };
    card.onDragBlocked = [&] { ++blocked; };

    // Se mueve antes de los 300 ms: es desplazar la lista.
    card.mouseDown(mouseAt(card, {40, 20}, {40, 20}));
    card.mouseDrag(mouseAt(card, {40, 60}, {40, 20}));
    CHECK(dragged == 0);
    card.mouseUp(mouseAt(card, {40, 60}, {40, 20}));

    // Mantenido 300 ms, el borde se marca y el siguiente movimiento arrastra.
    card.mouseDown(mouseAt(card, {40, 20}, {40, 20}));
    pump(LibraryCard::kArmMs + 120);
    CHECK(card.isArmed());
    card.mouseDrag(mouseAt(card, {40, 60}, {40, 20}));
    CHECK(dragged == 1);
    card.mouseUp(mouseAt(card, {40, 60}, {40, 20}));
    CHECK_FALSE(card.isArmed());

    card.setShowMode(true);
    card.mouseDown(mouseAt(card, {40, 20}, {40, 20}));
    pump(LibraryCard::kArmMs + 120);
    card.mouseDrag(mouseAt(card, {40, 60}, {40, 20}));
    CHECK(dragged == 1);
    CHECK(blocked == 1);
    card.mouseUp(mouseAt(card, {40, 60}, {40, 20}));
}

// ---------------------------------------------------------------------------------------------------------------------
// Conservado de la biblioteca anterior
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws078 widget: the Failed tab, the scan footer and Folders survive in the drawer",
                 "[ws078][widget][footer]")
{
    Drawer s;
    s.engine->library().addBlacklisted({"C:/Plugins/Roto.vst3", "crashed", "2026-10-01T10:00:00Z"});
    s.view.refresh();
    s.view.showTab(PluginLibraryView::Tab::Failed);
    CHECK(s.view.rowCount() == s.view.failedCount());
    CHECK(s.view.failedCount() >= 1);
    CHECK(s.view.rowFailure(0) != nullptr);
    CHECK(s.view.realizedCardCount() == 0); // la lista negra no usa tarjetas
    CHECK(s.view.listContent().getHeight() >= s.view.rowBounds(0).getBottom());
    s.view.showTab(PluginLibraryView::Tab::Plugins);

    int folders = 0;
    s.view.onFoldersRequested = [&] { ++folders; };
    click(s.view.foldersButton());
    CHECK(folders == 1);
    CHECK(s.view.footerBounds().contains(s.view.foldersButton().getBounds()));
    CHECK(s.view.footerBounds().contains(s.view.scanButton().getBounds()));
    CHECK(s.view.footerBounds().contains(s.view.scanAllButton().getBounds()));
    click(s.view.scanButton());
    CHECK(s.view.cancelButton().isVisible());
    CHECK(s.view.footerBounds().contains(s.view.cancelButton().getBounds()));
    CHECK_FALSE(s.view.scanButton().isVisible());
}

// ---------------------------------------------------------------------------------------------------------------------
// Auditoría de solapes: 3 tamaños de texto x 2 densidades x anchos 1366 y 1920
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws078 widget: no overlaps and no horizontal scroll at 3 text sizes, 2 densities and 2 widths",
                 "[ws078][widget][audit]")
{
    TextScaleGuard guard;
    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        for (const auto density : {Density::Normal, Density::Touch})
            for (const int hostWidth : {1366, 1920})
            {
                setCurrentTextScale(scale);
                const int width = libraryDrawerWidth(hostWidth, density == Density::Touch);
                const int height = hostWidth == 1366 ? 640 : 960;
                Drawer s(density, width, height);
                INFO("escala " << static_cast<int>(scale) << ", densidad "
                               << (density == Density::Touch ? "tactil" : "normal") << ", ancho " << hostWidth);
                s.view.setQuery("a"); // deja visibles «Quitar filtros» y «Borrar»
                s.view.selectRow(1);  // vista previa desplegada
                REQUIRE(s.view.selectedRow() == 1);
                const int ctl = layoutFor(density, scale).ctl;

                // Hijos directos visibles: dentro del cajón y sin pisarse entre sí.
                std::vector<juce::Component*> parts;
                for (auto* child : s.view.getChildren())
                    if (child->isVisible() && !child->getBounds().isEmpty())
                        parts.push_back(child);
                for (std::size_t i = 0; i < parts.size(); ++i)
                {
                    CHECK(s.view.getLocalBounds().contains(parts[i]->getBounds()));
                    for (std::size_t j = i + 1; j < parts.size(); ++j)
                    {
                        INFO(parts[i]->getTitle() << " / " << parts[j]->getTitle());
                        CHECK_FALSE(parts[i]->getBounds().intersects(parts[j]->getBounds()));
                    }
                }
                CHECK(s.view.listViewport().getBottom() <= s.view.footerBounds().getY());

                // Objetivos táctiles de la cabecera y los botones del pie.
                for (auto* b : {&s.view.closeButton(), &s.view.pluginsTabButton(), &s.view.failedTabButton(),
                                &s.view.filtersButton(), &s.view.foldersButton(), &s.view.scanButton(),
                                &s.view.scanAllButton(), &s.view.clearSearchButton(), &s.view.clearFiltersButton()})
                {
                    INFO(b->text());
                    CHECK(b->getHeight() >= ctl);
                    CHECK(b->getWidth() >= ctl);
                }
                CHECK(s.view.searchEditor().getHeight() >= ctl);

                // Lista: sin scroll horizontal; las tarjetas caben y su texto llega al mínimo legible.
                CHECK(s.view.listContent().getWidth() <= s.view.listViewport().getMaximumVisibleWidth());
                REQUIRE(s.view.cardAt(0) != nullptr);
                for (int row = 0; row < 3; ++row)
                {
                    auto* card = s.view.cardAt(row);
                    REQUIRE(card != nullptr);
                    CHECK(card->getRight() <= s.view.listContent().getWidth());
                    CHECK(card->layout().text.getWidth() >= card->metrics().textMin);
                    CHECK(card->getHeight() >= ctl);
                    CHECK(card->layout().star.getWidth() >= ctl);
                }
                // Vista previa: los botones «Añadir a» dentro, a su alto, sin pisarse.
                const auto preview = s.view.previewBounds();
                REQUIRE_FALSE(preview.isEmpty());
                CHECK(preview.getRight() <= s.view.listContent().getWidth());
                for (int i = 0; i < s.view.addToButtonCount(); ++i)
                {
                    auto* b = s.view.addToButton(i);
                    CHECK(preview.contains(b->getBounds()));
                    CHECK(b->getHeight() >= ctl);
                    for (int j = i + 1; j < s.view.addToButtonCount(); ++j)
                        CHECK_FALSE(b->getBounds().intersects(s.view.addToButton(j)->getBounds()));
                }
                // El panel de filtros desplegado tampoco se sale ni pisa la lista.
                s.view.setFiltersOpen(true);
                CHECK(s.view.listViewport().getBottom() <= s.view.footerBounds().getY());
                CHECK(s.view.listViewport().getHeight() > ctl);
                s.view.setFiltersOpen(false);
            }
}
