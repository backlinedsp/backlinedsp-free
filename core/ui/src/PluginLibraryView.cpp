#include "backlinedsp/ui/PluginLibraryView.h"

#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/ui/CardZone.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace backlinedsp::ui
{
namespace
{
juce::String u(const char* s)
{
    return juce::String::fromUTF8(s);
}

juce::String fromStd(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

int textWidth(const juce::Font& font, const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidthInt(font, text);
}

constexpr float kDimmedAlpha = 0.5f;

juce::String ellipsizeMiddle(const juce::Font& font, const juce::String& text, int maxWidth)
{
    if (textWidth(font, text) <= maxWidth)
        return text;
    const auto dots = juce::String::fromUTF8("…");
    for (int keep = text.length() - 1; keep > 2; --keep)
    {
        const int head = (keep + 1) / 2;
        const int tail = keep / 2;
        const auto candidate = text.substring(0, head) + dots + text.substring(text.length() - tail);
        if (textWidth(font, candidate) <= maxWidth)
            return candidate;
    }
    return dots;
}

void setTextIfChanged(WsButton& button, const juce::String& text)
{
    if (button.text() != text)
        button.setText(text);
}

/// Texto que parte en líneas por palabras dentro de `width`: mide y dibuja con el mismo diseño.
juce::TextLayout layoutText(const juce::Font& font, const juce::String& text, juce::Colour colour, int width)
{
    juce::AttributedString attributed;
    attributed.setWordWrap(juce::AttributedString::byWord);
    attributed.append(text, font, colour);
    juce::TextLayout layout;
    layout.createLayout(attributed, static_cast<float>(std::max(1, width)));
    return layout;
}

int wrappedHeight(const juce::Font& font, const juce::String& text, int width)
{
    return static_cast<int>(std::ceil(layoutText(font, text, juce::Colour(), width) /* sólo mide */.getHeight()));
}

/// Clave estable de un plugin del catálogo para la caché de imágenes (`ThumbnailCache` se indexa por PluginId): un hash
/// de «FORMATO:uid» en 1..2^31-1. Una colisión sólo mostraría la imagen de otro plugin; con unas decenas de miles de
/// tipos de plugin es despreciable.
PluginId cacheKeyOf(const PluginRef& ref)
{
    const auto text = std::string(toString(ref.format)) + ":" + ref.uid;
    return PluginId{static_cast<std::uint32_t>(std::hash<std::string>{}(text) % 0x7fffffffU) + 1U};
}

/// Rótulo del botón principal de la vista previa: una clave por forma (modo elegir o explorar, sustituir, «de todos
/// modos» al confirmar y «bloqueado en SHOW»).
juce::String chooseLabel(bool picking, bool replacing, bool anyway, bool locked)
{
    if (!picking)
    {
        if (anyway)
            return locked ? tr("app.library.choose.addAnywayLocked") : tr("app.library.choose.addAnyway");
        return locked ? tr("app.library.choose.addLocked") : tr("app.library.choose.add");
    }
    if (replacing)
    {
        if (anyway)
            return locked ? tr("app.library.choose.replaceAnywayLocked") : tr("app.library.choose.replaceAnyway");
        return locked ? tr("app.library.choose.replaceLocked") : tr("app.library.choose.replace");
    }
    if (anyway)
        return locked ? tr("app.library.choose.chooseAnywayLocked") : tr("app.library.choose.chooseAnyway");
    return locked ? tr("app.library.choose.chooseLocked") : tr("app.library.choose.choose");
}

std::string requestKeyOf(const PluginRef& ref)
{
    return std::string(toString(ref.format)) + ":" + ref.uid;
}

/// WS-083: huella de las colecciones (ids, nombres y plugins) para notar que alguien las cambió desde fuera (Ajustes).
std::string collectionsSignatureOf(const LibraryPrefs& prefs)
{
    std::string sig;
    for (const auto& c : prefs.collections())
    {
        sig += c.id + '' + c.name + '';
        for (const auto& item : c.items)
            sig += std::string(toString(item.key.format)) + ':' + item.key.uid + '';
        sig += '';
    }
    return sig;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Construcción
// ---------------------------------------------------------------------------------------------------------------------
PluginLibraryView::PluginLibraryView(IRackSource& rack, IPluginLibrarySource& library, LibraryPrefs& prefs)
    : rack_(rack), library_(library), prefs_(prefs), content_(*this)
{
    setTitle(tr("app.library.title"));
    help::set(close_, "library.close");
    help::set(search_, "library.search");
    help::set(clearSearch_, "library.clear-search");
    help::set(filtersButton_, "library.filters");
    help::set(clearFilters_, "library.clear-filters");
    help::set(tabPlugins_, "library.tab-plugins");
    help::set(tabFailed_, "library.tab-failed");
    help::set(tabTemplates_, "library.tab-templates");
    help::set(collectionButton_, "library.collection");
    help::set(previewCollection_, "library.preview-collection");
    help::set(choose_, "library.choose");
    help::set(chooseStay_, "library.choose-stay");
    help::set(cancelInsert_, "library.cancel-insert");
    help::set(scan_, "library.scan");
    help::set(scanAll_, "library.scan-all");
    help::set(cancel_, "library.cancel-scan");
    help::set(folders_, "library.folders");
    for (auto* c : std::initializer_list<juce::Component*>{
             &close_, &search_, &clearSearch_, &filtersButton_, &filterViewport_, &clearFilters_, &tabPlugins_,
             &tabFailed_, &tabTemplates_, &collectionButton_, &listViewport_, &scan_, &scanAll_, &cancel_, &folders_})
        addAndMakeVisible(*c);
    filterViewport_.setVisible(false);
    content_.addAndMakeVisible(choose_);
    content_.addAndMakeVisible(chooseStay_); // WS-113
    content_.addAndMakeVisible(cancelInsert_);
    content_.addChildComponent(previewCollection_); // WS-083
    addChildComponent(entry_);                      // WS-083: siempre por encima de todo

    filterViewport_.setViewedComponent(&filterContent_, false);
    filterViewport_.setScrollBarsShown(true, false);
    filterViewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    listViewport_.setViewedComponent(&content_, false);
    listViewport_.setScrollBarsShown(true, false);
    listViewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    listViewport_.onScrolled = [this] { syncCards(); };

    close_.setTitle(tr("app.library.a11y.close"));
    clearSearch_.setTitle(tr("app.library.a11y.clearSearch"));
    clearFilters_.setTitle(tr("app.library.a11y.clearFilters"));
    filtersButton_.setTitle(tr("app.library.a11y.filters"));
    tabPlugins_.setTitle(tr("app.library.a11y.tabPlugins"));
    tabFailed_.setTitle(tr("app.library.a11y.tabFailed"));
    tabTemplates_.setTitle(tr("app.library.a11y.tabTemplates"));
    collectionButton_.setTitle(tr("app.library.a11y.collection"));
    previewCollection_.setTitle(tr("app.library.a11y.previewCollection"));
    choose_.setTitle(tr("app.library.a11y.choose"));
    chooseStay_.setTitle(tr("app.library.a11y.chooseStay"));
    cancelInsert_.setTitle(tr("app.library.a11y.cancelInsert"));
    scan_.setTitle(tr("app.library.a11y.scan"));
    folders_.setTitle(tr("app.library.a11y.folders"));
    scanAll_.setTitle(tr("app.library.a11y.scanAll"));
    cancel_.setTitle(tr("app.library.a11y.cancelScan"));
    search_.setTitle(tr("app.library.a11y.search"));
    listViewport_.setTitle(tr("app.library.a11y.list"));

    search_.setMultiLine(false);
    search_.setReturnKeyStartsNewLine(false);
    search_.setScrollbarsShown(false);
    search_.setSelectAllWhenFocused(true);
    search_.onTextChange = [this]
    {
        if (updating_)
            return;
        filter_.query = search_.getText().toStdString();
        applyFilterChange();
    };
    search_.onEscapeKey = [this] { setQuery({}); };
    search_.onReturnKey = [this] { search_.giveAwayKeyboardFocus(); };

    close_.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    clearSearch_.onClick = [this] { setQuery({}); };
    clearFilters_.onClick = [this] { clearFilters(); };
    filtersButton_.onClick = [this] { setFiltersOpen(!filtersOpen_); };
    tabPlugins_.onClick = [this] { showTab(Tab::Plugins); };
    tabFailed_.onClick = [this] { showTab(Tab::Failed); };
    tabTemplates_.onClick = [this] { showTab(Tab::Templates); };
    collectionButton_.onClick = [this] { openCollectionMenu(); };
    previewCollection_.onClick = [this] { openCollectionPicker(); };
    choose_.onClick = [this] { chooseSelected(); };
    chooseStay_.onClick = [this] { chooseSelected(true); };
    cancelInsert_.onClick = [this] { cancelInsert(); };
    scan_.onClick = [this] { startScan(false); };
    scanAll_.onClick = [this] { startScan(true); };
    cancel_.onClick = [this] { cancelScan(); };
    folders_.onClick = [this]
    {
        if (onFoldersRequested)
            onFoldersRequested();
    };

    refresh();
}

PluginLibraryView::~PluginLibraryView()
{
    cards_.clear();
    filterViewport_.setViewedComponent(nullptr, false);
    listViewport_.setViewedComponent(nullptr, false);
}

// ---------------------------------------------------------------------------------------------------------------------
// Lectura de la fuente
// ---------------------------------------------------------------------------------------------------------------------
void PluginLibraryView::refresh()
{
    const auto& st = rack_.state();
    const bool showBefore = showMode_;
    const bool limitBefore = limitReached_;
    showMode_ = st.showMode;
    const float budgetBefore = budgetMs_;
    const auto checkBefore = check_;
    budgetMs_ = st.latencyBudgetMs;
    limitReached_ = !canAddOne(st.usage.pluginInstances.max, st.usage.pluginInstances.used);
    channelIds_.clear();
    for (const auto& c : st.channels)
        channelIds_.push_back(c.id);
    if (std::find(channelIds_.begin(), channelIds_.end(), browseChannel_) == channelIds_.end())
        browseChannel_ = channelIds_.empty() ? ChannelId{} : channelIds_.front();
    auto newTargets = addTargets(st);
    const bool targetsChanged =
        newTargets.size() != targets_.size() ||
        !std::equal(newTargets.begin(), newTargets.end(), targets_.begin(), [](const AddTarget& a, const AddTarget& b)
                    { return a.channel == b.channel && a.label == b.label; });
    targets_ = std::move(newTargets);

    const auto& catalog = library_.catalog();
    std::size_t signature = catalog.size();
    for (const auto& p : catalog)
    {
        signature = signature * 1099511628211ull + std::hash<std::string>{}(p.ref.uid);
        signature = signature * 31u + std::hash<std::string>{}(p.absolutePath);
        signature = signature * 31u + std::hash<int>{}(p.latencySamples48k); // WS-048 (b): un re-escaneo repinta
        signature = signature * 31u + (p.latencyVariesWithBuffer ? 1u : 0u);
    }
    const bool catalogChanged = signature != catalogSignature_ || catalog.size() != catalogSize_;
    auto newBlacklist = library_.blacklist();
    const bool blacklistChanged = newBlacklist != blacklist_;
    auto newScanner = library_.scanner();
    const bool scannerChanged = !(newScanner == scanner_);
    const auto collectionsNow = collectionsSignatureOf(prefs_); // WS-083
    const bool collectionsChangedOutside = collectionsNow != collectionsSignature_;
    collectionsSignature_ = collectionsNow;
    const bool progressOnly = !catalogChanged && !blacklistChanged && showBefore == showMode_ &&
                              limitBefore == limitReached_ && budgetBefore == budgetMs_ && !firstRefresh_ &&
                              !targetsChanged && !collectionsChangedOutside;
    scanner_ = std::move(newScanner);
    blacklist_ = std::move(newBlacklist);
    firstRefresh_ = false;

    if (catalogChanged)
    {
        catalogSignature_ = signature;
        catalogSize_ = catalog.size();
        rebuildChips();
    }
    if (targetsChanged)
        rebuildTargetButtons();
    if (!progressOnly)
    {
        rebuildRows();
        syncChips();
    }
    updateButtons();
    if (!progressOnly)
        repaint();
    else
    {
        if (scannerChanged)
            repaint(scanArea_);
        if (check_ != checkBefore) // WS-048 (b): la latencia del canal cambió (se añadió o quitó un plugin)
            layoutList();
        else if (const auto* sel = selectedRow_ >= 0 && tab_ == Tab::Plugins ? selectedPlugin() : nullptr;
                 sel != nullptr && showThumbnails_ && library_.catalogThumbnail(sel->ref) != previewThumbPayload_)
            layoutList(); // WS-093: llegó la miniatura de la vista previa (cambia su alto)
        else
            syncCards(); // por si llegó una miniatura de catálogo
    }
}

void PluginLibraryView::setPickTarget(std::optional<PickTarget> target)
{
    pick_ = target;
    stayResolve_ = false; // WS-203
    confirming_ = false;
    updateButtons();
    layoutList();
    resized();
    repaint();
}

void PluginLibraryView::setShowThumbnails(bool show)
{
    if (showThumbnails_ == show)
        return;
    showThumbnails_ = show;
    if (selectedRow_ >= 0 && tab_ == Tab::Plugins)
        layoutList(); // WS-093: la vista previa gana o pierde su miniatura (y ya sincroniza las tarjetas)
    else
        syncCards();
}

int PluginLibraryView::chainLength(ChannelId channel) const
{
    for (const auto& c : rack_.state().channels)
        if (c.id == channel)
            return static_cast<int>(c.slots.size());
    return 0;
}

juce::String PluginLibraryView::channelLabel(ChannelId channel) const
{
    const auto& channels = rack_.state().channels;
    for (std::size_t i = 0; i < channels.size(); ++i)
        if (channels[i].id == channel)
        {
            const int number = static_cast<int>(i) + 1;
            if (channels[i].name.empty())
                return tr("app.library.channel.label", {{"n", number}});
            return tr("app.library.channel.labelNamed", {{"n", number}, {"name", std::string_view(channels[i].name)}});
        }
    return {};
}

juce::String PluginLibraryView::targetText() const
{
    if (!pick_)
        return {};
    // El rótulo del canal («Canal 2 · Voz») entra como marcador de cada frase: una clave por forma.
    const auto channel = channelLabel(pick_->channel).toStdString();
    const std::string_view channelView(channel);
    if (pick_->newEffectBus)
        return tr("app.library.target.newBus", {{"channel", channelView}});
    if (pick_->place && !pick_->replace.isValid())
    {
        // WS-203: con colocación no hay hueco: «en paralelo con EQ voz» o «detrás de EQ voz» (o de la unión).
        std::string anchor;
        bool onPlugin = false;
        if (pick_->place->anchor.kind == EndpointKind::Plugin)
            for (const auto& c : rack_.state().channels)
                if (c.id == pick_->channel)
                    for (const auto& slot : c.slots)
                        if (slot.id.value == pick_->place->anchor.number)
                        {
                            anchor = slot.label;
                            onPlugin = true;
                        }
        const bool parallel = pick_->place->kind == PluginPlace::Kind::ParallelWith;
        if (onPlugin)
            return parallel ? tr("app.library.target.parallelPlugin",
                                 {{"channel", channelView}, {"anchor", std::string_view(anchor)}})
                            : tr("app.library.target.behindPlugin",
                                 {{"channel", channelView}, {"anchor", std::string_view(anchor)}});
        return parallel ? tr("app.library.target.parallelUnion", {{"channel", channelView}})
                        : tr("app.library.target.behindUnion", {{"channel", channelView}});
    }
    return pick_->replace.isValid()
               ? tr("app.library.target.replaceSlot", {{"channel", channelView}, {"gap", pick_->gap + 1}})
               : tr("app.library.target.slot", {{"channel", channelView}, {"gap", pick_->gap + 1}});
}

// ---------------------------------------------------------------------------------------------------------------------
// Filas y selección
// ---------------------------------------------------------------------------------------------------------------------
int PluginLibraryView::rowCount() const noexcept
{
    switch (tab_)
    {
    case Tab::Plugins:
        return static_cast<int>(rows_.size());
    case Tab::Templates:
        return static_cast<int>(templateRows_.size());
    case Tab::Failed:
        break;
    }
    return static_cast<int>(blacklist_.size());
}

int PluginLibraryView::totalPlugins() const noexcept
{
    return static_cast<int>(library_.catalog().size());
}

int PluginLibraryView::rowHeight() const
{
    return layoutFor(density(), currentTextScale()).libraryRow;
}

int PluginLibraryView::cardGap() const
{
    return layoutFor(density(), currentTextScale()).cardGap;
}

int PluginLibraryView::failedRowHeight() const
{
    const auto m = metricsFor(density());
    return std::max(m.controlHeight, 2 * m.fontHeight + 12);
}

int PluginLibraryView::starHitWidth() const
{
    return std::max(layoutFor(density(), currentTextScale()).ctl, 44);
}

const PluginDescription* PluginLibraryView::rowPlugin(int row) const
{
    if (tab_ != Tab::Plugins || row < 0 || row >= static_cast<int>(rows_.size()))
        return nullptr;
    const auto& catalog = library_.catalog();
    const auto index = rows_[static_cast<std::size_t>(row)];
    return index < catalog.size() ? &catalog[index] : nullptr;
}

const BlacklistEntry* PluginLibraryView::rowFailure(int row) const
{
    if (tab_ != Tab::Failed || row < 0 || row >= static_cast<int>(blacklist_.size()))
        return nullptr;
    return &blacklist_[static_cast<std::size_t>(row)];
}

const PluginDescription* PluginLibraryView::selectedPlugin() const
{
    if (!selectedKey_)
        return nullptr;
    for (const auto& p : library_.catalog())
        if (keyOf(p.ref) == *selectedKey_)
            return &p;
    return nullptr;
}

void PluginLibraryView::rebuildRows()
{
    // WS-083: una colección que se quitó (desde Ajustes, por ejemplo) deja de filtrar.
    if (!filter_.collection.empty() && prefs_.findCollection(filter_.collection) == nullptr)
        filter_.collection.clear();
    if (tab_ == Tab::Plugins)
        rows_ = filterPlugins(library_.catalog(), filter_, prefs_);
    else
        rows_.clear();

    // WS-083: los plugins de la colección que ya no están en el catálogo. Sólo con la colección como único filtro (los
    // demás filtros hablan de datos que de un plugin ausente no se conocen); la búsqueda sí se aplica al nombre.
    missingItems_.clear();
    if (tab_ == Tab::Plugins && !filter_.collection.empty() && !filter_.format && filter_.vendor.empty() &&
        filter_.category.empty() && !filter_.favoritesOnly && !filter_.recentOnly && !filter_.maxLatencyMs)
        if (const auto* collection = prefs_.findCollection(filter_.collection))
        {
            const auto words = foldText(filter_.query);
            for (const auto& item : missingCollectionItems(*collection, library_.catalog()))
            {
                const auto folded = foldText(item.name);
                bool all = true;
                std::size_t i = 0;
                while (i < words.size())
                {
                    while (i < words.size() && words[i] == ' ')
                        ++i;
                    const auto start = i;
                    while (i < words.size() && words[i] != ' ')
                        ++i;
                    if (i > start && folded.find(words.substr(start, i - start)) == std::string::npos)
                        all = false;
                }
                if (all)
                    missingItems_.push_back(item);
            }
        }
    rebuildTemplateRows();

    selectedRow_ = -1;
    if (tab_ == Tab::Plugins && selectedKey_)
    {
        for (int i = 0; i < static_cast<int>(rows_.size()); ++i)
            if (const auto* p = rowPlugin(i); p != nullptr && keyOf(p->ref) == *selectedKey_)
            {
                selectedRow_ = i;
                break;
            }
        if (selectedRow_ < 0)
            selectedKey_.reset(); // el filtro lo dejó fuera: sin selección
    }
    draggedRow_ = -1;
    cards_.clear(); // las filas cambiaron: las tarjetas se vuelven a realizar con los índices nuevos
    layoutList();
}

void PluginLibraryView::selectRow(int row)
{
    if (tab_ != Tab::Plugins)
        return;
    const auto* p = rowPlugin(row);
    selectedRow_ = p != nullptr ? row : -1;
    if (p == nullptr || !selectedKey_ || keyOf(p->ref) != *selectedKey_)
        confirming_ = false; // WS-048 (b): otra fila, otra decisión
    if (p != nullptr)
        selectedKey_ = keyOf(p->ref);
    else
        selectedKey_.reset();
    if (p != nullptr && pick_ && pick_->newEffectBus)
    {
        if (!isVisible())
            return; // un segundo toque sobre una biblioteca que ya se cerró al crear el bus no crea otro
        // WS-163 (c): «+ Bus de efecto»: tocar la tarjeta del plugin crea el bus (un toque, sin «Elegir»).
        updateButtons();
        chooseSelected();
        return;
    }
    updateButtons();
    layoutList();
    if (selectedRow_ >= 0 && selectedRow_ < static_cast<int>(rowTops_.size()) - 1)
    {
        // La vista previa se despliega bajo la tarjeta: se deja a la vista entera (o, si no cabe, desde la tarjeta).
        const int top = rowTops_[static_cast<std::size_t>(selectedRow_)];
        const int bottom = top + rowHeight() + previewHeight_;
        const int viewTop = listViewport_.getViewPositionY();
        const int viewH = listViewport_.getMaximumVisibleHeight();
        if (top < viewTop)
            listViewport_.setViewPosition(0, top);
        else if (bottom > viewTop + viewH)
            listViewport_.setViewPosition(0, std::min(top, bottom - viewH));
    }
}

void PluginLibraryView::scrollListTo(int row)
{
    if (row < 0 || row + 1 >= static_cast<int>(rowTops_.size()))
        return;
    const int top = rowTops_[static_cast<std::size_t>(row)];
    const int bottom = rowTops_[static_cast<std::size_t>(row) + 1];
    const int viewTop = listViewport_.getViewPositionY();
    const int viewH = listViewport_.getMaximumVisibleHeight();
    if (top < viewTop)
        listViewport_.setViewPosition(0, top);
    else if (bottom > viewTop + viewH)
        listViewport_.setViewPosition(0, bottom - viewH);
}

juce::Rectangle<int> PluginLibraryView::rowBounds(int row) const
{
    if (tab_ == Tab::Templates)
        return row >= 0 && row < static_cast<int>(templateRows_.size())
                   ? templateRows_[static_cast<std::size_t>(row)].area
                   : juce::Rectangle<int>{};
    if (row < 0 || row + 1 >= static_cast<int>(rowTops_.size()))
        return {};
    const int h = tab_ == Tab::Plugins ? rowHeight() : failedRowHeight();
    return {0, rowTops_[static_cast<std::size_t>(row)], content_.getWidth(), h};
}

LibraryCard* PluginLibraryView::cardAt(int row)
{
    const auto it = cards_.find(row);
    return it == cards_.end() ? nullptr : it->second.get();
}

void PluginLibraryView::listClicked(juce::Point<int> position)
{
    if (tab_ == Tab::Plugins)
    {
        // WS-083: «Quitar» de un plugin no instalado de la colección.
        for (int i = 0; i < static_cast<int>(missingRowAreas_.size()); ++i)
        {
            const auto& area = missingRowAreas_[static_cast<std::size_t>(i)];
            if (area.contains(position) && position.x >= area.getRight() - std::max(retryHitWidth(), starHitWidth()))
            {
                removeMissingRow(i);
                return;
            }
        }
        return;
    }
    if (tab_ != Tab::Failed)
        return;
    const int h = failedRowHeight();
    const int row = position.y / std::max(1, h);
    if (row < 0 || row >= static_cast<int>(blacklist_.size()))
        return;
    if (position.x >= content_.getWidth() - std::max(retryHitWidth(), starHitWidth()))
        retryRow(row);
}

int PluginLibraryView::retryHitWidth() const
{
    const auto font = theme().uiFont(density(), true);
    return std::max(textWidth(font, tr("app.library.button.retry")) + 2 * spacing::l, 96);
}

void PluginLibraryView::toggleFavoriteRow(int row)
{
    const auto* p = rowPlugin(row);
    if (p == nullptr)
        return;
    const auto name = p->ref.name;
    const bool now = prefs_.toggleFavorite(keyOf(p->ref));
    if (filter_.favoritesOnly)
        rebuildRows();
    else if (auto* card = cardAt(row))
        updateCardModel(row, *card);
    updateButtons();
    if (onResult)
        onResult(CommandResult::Ok, now ? tr("app.library.msg.favoriteAdded", {{"name", std::string_view(name)}})
                                        : tr("app.library.msg.favoriteRemoved", {{"name", std::string_view(name)}}));
}

// ---------------------------------------------------------------------------------------------------------------------
// Arrastre desde la biblioteca (WS-078)
// ---------------------------------------------------------------------------------------------------------------------
juce::var PluginLibraryView::dragDescriptionFor(int row) const
{
    const auto* p = rowPlugin(row);
    return p != nullptr ? CardZone::libraryDragDescription(*p) : juce::var();
}

void PluginLibraryView::beginDragRow(int row, const juce::MouseEvent& e)
{
    const auto* p = rowPlugin(row);
    auto* card = cardAt(row);
    if (p == nullptr || card == nullptr)
        return;
    auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this);
    if (container == nullptr || container->isDragAndDropActive())
        return;
    auto image = card->createComponentSnapshot(card->getLocalBounds(), true, 1.0f);
    image.multiplyAllAlphas(0.75f); // tarjeta semitransparente, como las del rack
    const juce::Point<int> offset = -e.getMouseDownPosition();
    draggedRow_ = row;
    card->setDragging(true);
    container->startDragging(dragDescriptionFor(row), card, juce::ScaledImage(image), false, &offset);
}

void PluginLibraryView::endDrag()
{
    if (draggedRow_ < 0)
        return;
    if (auto* card = cardAt(draggedRow_))
        card->setDragging(false);
    draggedRow_ = -1;
}

// ---------------------------------------------------------------------------------------------------------------------
// Filtros
// ---------------------------------------------------------------------------------------------------------------------
void PluginLibraryView::applyFilterChange()
{
    confirming_ = false;
    rebuildRows();
    syncChips();
    updateButtons();
    repaint();
}

void PluginLibraryView::setQuery(const juce::String& text)
{
    updating_ = true;
    search_.setText(text, false);
    updating_ = false;
    filter_.query = text.toStdString();
    applyFilterChange();
}

void PluginLibraryView::toggleFormat(PluginFormatId format)
{
    filter_.format = (filter_.format && *filter_.format == format) ? std::nullopt : std::optional(format);
    applyFilterChange();
}

void PluginLibraryView::toggleVendor(const std::string& vendor)
{
    filter_.vendor = filter_.vendor == vendor ? std::string{} : vendor;
    applyFilterChange();
}

void PluginLibraryView::toggleCategory(const std::string& category)
{
    filter_.category = filter_.category == category ? std::string{} : category;
    applyFilterChange();
}

void PluginLibraryView::toggleFavoritesFilter()
{
    filter_.favoritesOnly = !filter_.favoritesOnly;
    applyFilterChange();
}

void PluginLibraryView::toggleRecentFilter()
{
    filter_.recentOnly = !filter_.recentOnly;
    applyFilterChange();
}

void PluginLibraryView::setMaxLatency(std::optional<double> maxMs)
{
    filter_.maxLatencyMs = maxMs;
    applyFilterChange();
}

void PluginLibraryView::setSort(LibrarySort sort)
{
    filter_.sort = sort;
    applyFilterChange();
}

void PluginLibraryView::clearFilters()
{
    const auto sort = filter_.sort; // el orden no es un filtro
    filter_ = {};
    filter_.sort = sort;
    updating_ = true;
    search_.setText({}, false);
    updating_ = false;
    applyFilterChange();
}

void PluginLibraryView::showTab(Tab tab)
{
    if (tab_ == tab)
        return;
    tab_ = tab;
    applyFilterChange();
}

void PluginLibraryView::setFiltersOpen(bool open)
{
    if (filtersOpen_ == open)
        return;
    filtersOpen_ = open;
    filtersButton_.setSelected(open);
    resized();
    repaint();
}

void PluginLibraryView::addChip(std::vector<Chip>& into, juce::Component& parent, ChipKind kind,
                                const juce::String& text, PluginFormatId format, std::string value)
{
    Chip chip;
    chip.kind = kind;
    chip.format = format;
    chip.value = std::move(value);
    chip.button = std::make_unique<WsButton>(text);
    chip.button->setStyle(theme(), density());
    switch (kind)
    {
    case ChipKind::Format:
        help::set(*chip.button, "library.chip-format");
        break;
    case ChipKind::Vendor:
        help::set(*chip.button, "library.chip-vendor");
        break;
    case ChipKind::Category:
        help::set(*chip.button, "library.chip-category");
        break;
    case ChipKind::Favorites:
        help::set(*chip.button, "library.chip-favorites");
        break;
    case ChipKind::Recent:
        help::set(*chip.button, "library.chip-recent");
        break;
    case ChipKind::MaxLatency:
        help::set(*chip.button, "library.chip-latency");
        break;
    case ChipKind::Sort:
        help::set(*chip.button, "library.chip-sort");
        break;
    }
    chip.button->onClick = [this, kind, format, value = chip.value]
    {
        switch (kind)
        {
        case ChipKind::Format:
            toggleFormat(format);
            break;
        case ChipKind::Vendor:
            toggleVendor(value);
            break;
        case ChipKind::Category:
            toggleCategory(value);
            break;
        case ChipKind::Favorites:
            toggleFavoritesFilter();
            break;
        case ChipKind::Recent:
            toggleRecentFilter();
            break;
        case ChipKind::MaxLatency:
        {
            const std::optional<double> wanted = value.empty() ? std::nullopt : std::optional(std::stod(value));
            setMaxLatency(wanted && filter_.maxLatencyMs == wanted ? std::nullopt : wanted);
            break;
        }
        case ChipKind::Sort:
            setSort(value == "latency" ? LibrarySort::Latency : LibrarySort::Name);
            break;
        }
    };
    parent.addAndMakeVisible(*chip.button);
    into.push_back(std::move(chip));
}

void PluginLibraryView::rebuildChips()
{
    for (auto& c : chips_)
        filterContent_.removeChildComponent(c.button.get());
    chips_.clear();
    for (auto& c : rowChips_)
        removeChildComponent(c.button.get());
    rowChips_.clear();
    const auto& catalog = library_.catalog();

    const auto add = [this](ChipKind kind, const juce::String& text, PluginFormatId format, std::string value)
    { addChip(chips_, filterContent_, kind, text, format, std::move(value)); };
    add(ChipKind::Favorites, tr("app.library.chip.favorites"), PluginFormatId::Vst3, {});
    add(ChipKind::Recent, tr("app.library.chip.recent"), PluginFormatId::Vst3, {});
    for (const auto f : formatsOf(catalog))
        add(ChipKind::Format, juce::String(std::string(toString(f))), f, {});
    for (const auto& c : categoriesOf(catalog))
        add(ChipKind::Category, fromStd(c), PluginFormatId::Vst3, c);
    for (const auto& v : vendorsOf(catalog))
        add(ChipKind::Vendor, fromStd(v), PluginFormatId::Vst3, v);
    chips_[0].button->setTitle(tr("app.library.chip.favoritesTitle"));
    chips_[1].button->setTitle(tr("app.library.chip.recentTitle"));
    // WS-048 (b): tope de latencia y orden. Van al final del vector para no mover los índices de los chips anteriores.
    for (const double ms : kLatencyFilterChoicesMs)
    {
        add(ChipKind::MaxLatency, fromStd(latencyFilterText(ms)), PluginFormatId::Vst3,
            std::to_string(static_cast<int>(ms)));
        chips_.back().button->setTitle(
            tr("app.library.chip.latencyTitleFull", {{"ms", std::string_view(formatMs(ms))}}));
    }
    add(ChipKind::MaxLatency, fromStd(latencyFilterText(std::nullopt)), PluginFormatId::Vst3, {});
    chips_.back().button->setTitle(tr("app.library.chip.latencyAnyTitle"));
    add(ChipKind::Sort, tr("app.library.chip.sortName"), PluginFormatId::Vst3, "name");
    chips_.back().button->setTitle(tr("app.library.chip.sortNameTitle"));
    add(ChipKind::Sort, tr("app.library.chip.sortLatency"), PluginFormatId::Vst3, "latency");
    chips_.back().button->setTitle(tr("app.library.chip.sortLatencyTitle"));

    // WS-078: fila compacta, en este orden de prioridad: Formato, Latencia (≤ 1 / 3 / 10 ms), Favoritos y Familia. Lo
    // que no cabe queda en el panel «Filtros (n)».
    const auto addRow = [this](ChipKind kind, const juce::String& text, PluginFormatId format, std::string value)
    { addChip(rowChips_, *this, kind, text, format, std::move(value)); };
    for (const auto f : formatsOf(catalog))
        addRow(ChipKind::Format, juce::String(std::string(toString(f))), f, {});
    for (const double ms : kLatencyFilterChoicesMs)
    {
        addRow(ChipKind::MaxLatency, fromStd(latencyFilterText(ms)), PluginFormatId::Vst3,
               std::to_string(static_cast<int>(ms)));
        rowChips_.back().button->setTitle(
            tr("app.library.chip.latencyTitle", {{"ms", std::string_view(formatMs(ms))}}));
    }
    addRow(ChipKind::Favorites, tr("app.library.chip.favorites"), PluginFormatId::Vst3, {});
    rowChips_.back().button->setTitle(tr("app.library.chip.favoritesTitle"));
    for (const auto& c : categoriesOf(catalog))
        addRow(ChipKind::Category, fromStd(c), PluginFormatId::Vst3, c);
    filterContent_.setSize(filterViewport_.getMaximumVisibleWidth(),
                           layoutFilters(filterViewport_.getMaximumVisibleWidth()));
    resized();
}

void PluginLibraryView::syncChips()
{
    const auto sync = [this](std::vector<Chip>& chips)
    {
        for (auto& c : chips)
        {
            bool on = false;
            switch (c.kind)
            {
            case ChipKind::Format:
                on = filter_.format && *filter_.format == c.format;
                break;
            case ChipKind::Vendor:
                on = filter_.vendor == c.value;
                break;
            case ChipKind::Category:
                on = filter_.category == c.value;
                break;
            case ChipKind::Favorites:
                on = filter_.favoritesOnly;
                break;
            case ChipKind::Recent:
                on = filter_.recentOnly;
                break;
            case ChipKind::MaxLatency:
                on = c.value.empty() ? !filter_.maxLatencyMs.has_value()
                                     : (filter_.maxLatencyMs && *filter_.maxLatencyMs == std::stod(c.value));
                break;
            case ChipKind::Sort:
                on = (c.value == "latency") == (filter_.sort == LibrarySort::Latency);
                break;
            }
            c.button->setSelected(on);
        }
    };
    sync(chips_);
    sync(rowChips_);
}

WsButton* PluginLibraryView::chip(int index)
{
    return index >= 0 && index < chipCount() ? chips_[static_cast<std::size_t>(index)].button.get() : nullptr;
}

WsButton* PluginLibraryView::chipByText(const juce::String& text)
{
    for (auto& c : chips_)
        if (c.button->text().contains(text))
            return c.button.get();
    return nullptr;
}

WsButton* PluginLibraryView::compactChip(int index)
{
    return index >= 0 && index < compactChipCount() ? rowChips_[static_cast<std::size_t>(index)].button.get() : nullptr;
}

int PluginLibraryView::compactChipsVisible() const
{
    return compactVisible_;
}

WsButton* PluginLibraryView::addToButton(int index)
{
    return index >= 0 && index < addToButtonCount() ? targetButtons_[static_cast<std::size_t>(index)].get() : nullptr;
}

int PluginLibraryView::layoutFilters(int width)
{
    const auto m = metricsFor(density());
    const int ctrl = m.controlHeight;
    const int captionH = m.fontHeight + 10;
    captions_.clear();
    int y = 0;
    const auto section = [&](const juce::String& title, const std::function<bool(const Chip&)>& pred)
    {
        if (!std::any_of(chips_.begin(), chips_.end(), pred))
            return;
        captions_.push_back({{0, y, width, captionH}, title});
        y += captionH;
        int x = 0;
        for (auto& c : chips_)
        {
            if (!pred(c))
                continue;
            const int w = std::clamp(c.button->idealWidth(), ctrl, std::max(width, ctrl));
            if (x > 0 && x + w > width)
            {
                x = 0;
                y += ctrl + m.gap;
            }
            c.button->setBounds(x, y, w, ctrl);
            x += w + m.gap;
        }
        y += ctrl + 2 * m.gap;
    };
    section(tr("app.library.section.show"),
            [](const Chip& c) { return c.kind == ChipKind::Favorites || c.kind == ChipKind::Recent; });
    section(tr("app.library.section.sort"), [](const Chip& c) { return c.kind == ChipKind::Sort; });
    section(tr("app.library.section.latency"), [](const Chip& c) { return c.kind == ChipKind::MaxLatency; });
    section(tr("app.library.section.format"), [](const Chip& c) { return c.kind == ChipKind::Format; });
    section(tr("app.library.section.category"), [](const Chip& c) { return c.kind == ChipKind::Category; });
    section(tr("app.library.section.vendor"), [](const Chip& c) { return c.kind == ChipKind::Vendor; });
    return y;
}

void PluginLibraryView::layoutCompactRow(juce::Rectangle<int> row)
{
    const auto m = metricsFor(density());
    const int ctrl = m.controlHeight;
    const int moreW = std::max(ctrl, filtersButton_.idealWidth());
    // WS-083: «Colección ▾» está siempre a la vista, junto a «Filtros (n)»: sólo los chips ceden sitio.
    const int collW = std::min(std::max(ctrl, collectionButton_.idealWidth()), std::max(ctrl, row.getWidth() / 3));
    std::vector<int> widths;
    for (const auto& c : rowChips_)
        widths.push_back(std::max(ctrl, c.button->idealWidth()));
    const int fit = filterChipsThatFit(widths, row.getWidth() - collW - m.gap, m.gap, moreW);
    compactVisible_ = fit;
    int x = row.getX();
    for (std::size_t i = 0; i < rowChips_.size(); ++i)
    {
        auto& b = *rowChips_[i].button;
        const bool visible = static_cast<int>(i) < fit;
        b.setVisible(visible);
        b.setBounds(x, row.getY(), widths[i], ctrl);
        if (visible)
            x += widths[i] + m.gap;
    }
    filtersButton_.setBounds(row.getRight() - moreW, row.getY(), moreW, ctrl);
    collectionButton_.setBounds(row.getRight() - moreW - m.gap - collW, row.getY(), collW, ctrl);
}

// ---------------------------------------------------------------------------------------------------------------------
// Acciones
// ---------------------------------------------------------------------------------------------------------------------
void PluginLibraryView::say(const juce::String& text, NoticeClass cls)
{
    if (onStatus)
        onStatus(text, cls);
}

void PluginLibraryView::report(CommandResult result, const juce::String& okText)
{
    if (onResult)
        onResult(result, okText);
}

void PluginLibraryView::stepBrowseChannel(int delta)
{
    if (channelIds_.empty())
        return;
    auto it = std::find(channelIds_.begin(), channelIds_.end(), browseChannel_);
    int index = it == channelIds_.end() ? 0 : static_cast<int>(it - channelIds_.begin());
    index = (index + delta + static_cast<int>(channelIds_.size())) % static_cast<int>(channelIds_.size());
    browseChannel_ = channelIds_[static_cast<std::size_t>(index)];
    confirming_ = false; // WS-048 (b): otro canal, otra cuenta
    updateButtons();
    layoutList();
}

void PluginLibraryView::addToChannel(ChannelId channel)
{
    if (!channel.isValid())
        return;
    if (channel != browseChannel_)
    {
        browseChannel_ = channel;
        confirming_ = false; // otro canal, otra cuenta
        updateButtons();
    }
    chooseSelected();
}

void PluginLibraryView::chooseSelected(bool stay)
{
    const auto* plugin = selectedPlugin();
    if (plugin == nullptr)
    {
        say(tr("app.library.msg.pickPlugin"), NoticeClass::CommandError);
        return;
    }
    ChannelId channel;
    int gap = 0;
    if (pick_)
    {
        channel = pick_->channel;
        gap = pick_->gap;
    }
    else
    {
        channel = browseChannel_;
        gap = chainLength(channel);
    }
    if (!channel.isValid())
    {
        say(tr("app.library.msg.noChannel"), NoticeClass::CommandError);
        return;
    }
    const auto ref = plugin->ref; // copia: el catálogo puede cambiar con la respuesta
    if (pick_ && pick_->newEffectBus)
    {
        // WS-163 (c): bus, plugin y envío del canal en UNA orden; la fila nueva queda a −∞ en la Cadena del canal.
        const auto request = effectBusRequest(rack_.state(), channel, *plugin);
        const auto r = rack_.addBusWithPlugin(request);
        juce::String text;
        if (r == CommandResult::Ok)
        {
            prefs_.markUsed(keyOf(ref));
            text = fromStd(effectBusCreatedText(request.name));
        }
        refresh();
        report(r, text);
        if (r == CommandResult::Ok && onPicked)
            onPicked();
        return;
    }
    const bool replacing = pick_ && pick_->replace.isValid();
    stay = stay && pick_ && !replacing; // WS-113: «Añadir y seguir» sólo al añadir desde el modo elegir
    // WS-048 (b): si el canal pasaría del presupuesto de latencia, la primera pulsación sólo avisa y pide confirmar.
    if (!showMode_ && !limitReached_)
    {
        refreshInsertCheck();
        if (check_.exceeds && !confirming_)
        {
            confirming_ = true;
            updateButtons();
            layoutList();
            say(tr("app.library.msg.confirmInsert", {{"warning", std::string_view(insertWarningText(check_))}}),
                NoticeClass::GestureHint);
            return;
        }
    }
    confirming_ = false;
    // WS-203: con colocación («+ Rama en paralelo», «+ Plugin detrás» en un canal con ramas) el plugin entra con una
    // sola orden; «Añadir y seguir» pone el siguiente detrás del que se acaba de añadir.
    if (stay && pick_ && pick_->place && stayResolve_)
        resolveStayAnchor(channel);
    std::vector<PluginId> idsBefore;
    if (stay && pick_ && pick_->place)
        idsBefore = pluginIdsOf(channel);
    const bool placed = !replacing && pick_ && pick_->place.has_value();
    const auto r = replacing ? rack_.replacePlugin(pick_->replace, ref)
                   : placed  ? library_.addPluginPlaced(channel, ref, *pick_->place)
                             : library_.addPlugin(channel, ref, gap);
    juce::String text;
    if (r == CommandResult::Ok)
    {
        prefs_.markUsed(keyOf(ref));
        const auto channelText = channelLabel(channel).toStdString();
        text = replacing ? tr("app.library.msg.replaced",
                              {{"name", std::string_view(ref.name)}, {"channel", std::string_view(channelText)}})
                         : tr("app.library.msg.added",
                              {{"name", std::string_view(ref.name)}, {"channel", std::string_view(channelText)}});
    }
    refresh();
    report(r, text);
    if (r == CommandResult::Ok && stay)
    {
        // WS-113: el cajón sigue abierto; el siguiente plugin va detrás del que se acaba de añadir
        ++pick_->gap;
        if (pick_->place)
        {
            stayBefore_ = std::move(idsBefore);
            stayResolve_ = true;
            resolveStayAnchor(channel); // con el motor real el plugin aún no está: se resuelve en la próxima pulsación
        }
        updateButtons();
        repaint();
        return;
    }
    if (r == CommandResult::Ok && pick_ && onPicked)
        onPicked();
}

std::vector<PluginId> PluginLibraryView::pluginIdsOf(ChannelId channel) const
{
    std::vector<PluginId> ids;
    for (const auto& c : rack_.state().channels)
        if (c.id == channel)
            for (const auto& slot : c.slots)
                ids.push_back(slot.id);
    return ids;
}

void PluginLibraryView::resolveStayAnchor(ChannelId channel)
{
    if (!pick_ || !pick_->place || !stayResolve_)
        return;
    for (const auto id : pluginIdsOf(channel))
        if (std::find(stayBefore_.begin(), stayBefore_.end(), id) == stayBefore_.end())
        {
            pick_->place = PluginPlace{PluginPlace::Kind::After, Endpoint{EndpointKind::Plugin, id.value}};
            stayResolve_ = false;
            return;
        }
}

void PluginLibraryView::cancelInsert()
{
    if (!confirming_)
        return;
    confirming_ = false;
    updateButtons();
    layoutList();
    say(tr("app.library.msg.insertCancelled"), NoticeClass::Confirmation);
}

void PluginLibraryView::refreshInsertCheck()
{
    const auto* plugin = selectedPlugin();
    if (plugin == nullptr || tab_ != Tab::Plugins)
    {
        check_ = {};
        return;
    }
    const ChannelId channel = pick_ ? pick_->channel : browseChannel_;
    double channelMs = 0.0;
    double replacedMs = 0.0;
    if (channel.isValid())
        channelMs = channelOwnLatencyMs(rack_.chainState(channel));
    if (pick_ && pick_->replace.isValid())
        for (const auto& c : rack_.state().channels)
            for (const auto& slot : c.slots)
                if (slot.id == pick_->replace && slot.active && !slot.bypass)
                    replacedMs = static_cast<double>(slot.latencyMs);
    check_ = checkInsertLatency(budgetMs_, channelMs, *plugin, replacedMs);
    if (confirming_ && !check_.exceeds)
        confirming_ = false;
}

void PluginLibraryView::refreshKeyChips()
{
    keyChips_ = {};
    const auto* plugin = selectedPlugin();
    if (plugin == nullptr)
        return;
    const auto key = keyOf(plugin->ref);
    // Con el plugin ya cargado en el rack, sus parámetros dan los nombres de los chips.
    const std::string format(toString(plugin->ref.format));
    std::vector<ParamView> loaded;
    for (const auto& c : rack_.state().channels)
    {
        for (const auto& slot : c.slots)
            if (slot.uid == plugin->ref.uid && slot.format == format)
            {
                loaded = rack_.pluginDetail(slot.id).params;
                break;
            }
        if (!loaded.empty())
            break;
    }
    keyChips_ = previewKeyChips(prefs_, key, loaded.empty() ? nullptr : &loaded);
}

void PluginLibraryView::startScan(bool rescanAll)
{
    if (showMode_)
        say(tr("app.library.msg.showScan"), NoticeClass::GestureHint);
    library_.setExtraScanPaths(usableScanFolders(prefs_)); // WS-087
    const auto r = library_.startScan(rescanAll);
    refresh();
    report(r, rescanAll ? tr("app.library.msg.scanStartedAll") : tr("app.library.msg.scanStarted"));
}

void PluginLibraryView::cancelScan()
{
    const auto r = library_.cancelScan();
    refresh();
    report(r, tr("app.library.msg.scanCancelled"));
}

void PluginLibraryView::retryRow(int row)
{
    const auto* entry = rowFailure(row);
    if (entry == nullptr)
        return;
    const auto path = entry->path;
    const auto r = library_.unblacklist(path);
    if (r == CommandResult::Ok)
    {
        if (showMode_)
            say(tr("app.library.msg.showScan"), NoticeClass::GestureHint);
        library_.setExtraScanPaths(usableScanFolders(prefs_)); // WS-087
        library_.startScan(false);
    }
    refresh();
    report(r, tr("app.library.msg.retrying", {{"file", std::string_view(fileNameOf(path))}}));
}

// ---------------------------------------------------------------------------------------------------------------------
// Botones, estilo y layout
// ---------------------------------------------------------------------------------------------------------------------
void PluginLibraryView::rebuildTargetButtons()
{
    for (auto& b : targetButtons_)
        content_.removeChildComponent(b.get());
    targetButtons_.clear();
    for (const auto& t : targets_)
    {
        auto b = std::make_unique<WsButton>(fromStd(t.label));
        b->setStyle(theme(), density());
        b->setTitle(tr("app.library.addTo.a11y", {{"label", std::string_view(t.label)}}));
        help::set(*b, "library.add-to-channel");
        const auto channel = t.channel;
        b->onClick = [this, channel] { addToChannel(channel); };
        content_.addChildComponent(*b);
        targetButtons_.push_back(std::move(b));
    }
}

void PluginLibraryView::updateButtons()
{
    const int total = totalPlugins();
    const int shown = static_cast<int>(rows_.size());
    setTextIfChanged(tabPlugins_, tab_ == Tab::Plugins && filter_.active()
                                      ? tr("app.library.tab.pluginsFiltered", {{"shown", shown}, {"total", total}})
                                      : tr("app.library.tab.plugins", {{"total", total}}));
    setTextIfChanged(tabFailed_, tr("app.library.tab.failed", {{"n", failedCount()}}));
    setTextIfChanged(tabTemplates_,
                     tr("app.library.tab.templates",
                        {{"n", templates_ != nullptr ? static_cast<int>(templates_->templates().size()) : 0}}));
    tabPlugins_.setSelected(tab_ == Tab::Plugins);
    tabFailed_.setSelected(tab_ == Tab::Failed);
    tabTemplates_.setSelected(tab_ == Tab::Templates);
    const auto collectionText = collectionButtonText();
    const bool collectionTextChanged = collectionButton_.text() != collectionText;
    setTextIfChanged(collectionButton_, collectionText);
    collectionButton_.setSelected(!filter_.collection.empty());

    const bool filterActive = filter_.active();
    const bool clearWasVisible = clearFilters_.isVisible();
    clearFilters_.setVisible(filterActive);
    clearSearch_.setVisible(!filter_.query.empty());
    const auto filtersText = fromStd(filtersButtonText(activeFilterCount(filter_)));
    const bool filtersTextChanged = filtersButton_.text() != filtersText;
    setTextIfChanged(filtersButton_, filtersText);
    filtersButton_.setSelected(filtersOpen_);

    const bool running = scanner_.running;
    scan_.setVisible(!running);
    scanAll_.setVisible(!running);
    cancel_.setVisible(running);

    refreshInsertCheck();
    const auto* plugin = selectedPlugin();
    const bool detail = plugin != nullptr && tab_ == Tab::Plugins;
    previewCollection_.setVisible(detail);
    if (detail)
    {
        const auto memberOf = prefs_.collectionsOf(keyOf(plugin->ref)).size();
        setTextIfChanged(previewCollection_, memberOf == 0
                                                 ? tr("app.library.preview.collection")
                                                 : tr("app.library.preview.collectionCount", {{"n", memberOf}}));
    }
    cancelInsert_.setVisible(detail && confirming_);
    // Modo elegir: el botón principal de siempre. Modo explorar: «Añadir a: n · Nombre» (un botón por canal); el
    // principal sólo aparece para confirmar el paso del presupuesto.
    choose_.setVisible(detail && (pick_ || confirming_));
    for (std::size_t i = 0; i < targetButtons_.size(); ++i)
    {
        auto& b = *targetButtons_[i];
        b.setVisible(detail && !pick_);
        b.setAlpha(showMode_ || limitReached_ ? kDimmedAlpha + 0.1f : 1.0f);
        b.setSelected(confirming_ && i < targets_.size() && targets_[i].channel == browseChannel_);
    }
    setTextIfChanged(choose_,
                     chooseLabel(pick_.has_value(), pick_ && pick_->replace.isValid(), confirming_, showMode_));
    choose_.setAlpha(showMode_ || limitReached_ ? kDimmedAlpha + 0.1f : 1.0f);
    chooseStay_.setVisible(detail && pick_ && !pick_->replace.isValid() && !pick_->newEffectBus);
    chooseStay_.setAlpha(showMode_ || limitReached_ ? kDimmedAlpha + 0.1f : 1.0f);

    if (clearWasVisible != filterActive || filtersTextChanged || collectionTextChanged)
        resized();
}

void PluginLibraryView::styleChanged()
{
    const auto& t = theme();
    const auto d = density();
    for (auto* b : {&close_, &clearSearch_, &clearFilters_, &filtersButton_, &tabPlugins_, &tabFailed_, &tabTemplates_,
                    &collectionButton_, &previewCollection_, &choose_, &chooseStay_, &cancelInsert_, &scan_, &scanAll_,
                    &cancel_, &folders_})
        b->setStyle(t, d);
    entry_.setStyle(t, d); // WS-083
    if (panel_)
        panel_->setStyle(t, d);
    for (auto& row : templateRows_)
        for (auto& b : row.apply)
            b->setStyle(t, d);
    for (auto& c : chips_)
        c.button->setStyle(t, d);
    for (auto& c : rowChips_)
        c.button->setStyle(t, d);
    for (auto& b : targetButtons_)
        b->setStyle(t, d);
    for (auto& [row, card] : cards_)
        card->setStyle(t.mode(), d, currentTextScale());

    search_.setFont(t.uiFont(d));
    search_.setColour(juce::TextEditor::backgroundColourId, t.surface());
    search_.setColour(juce::TextEditor::textColourId, t.textPrimary());
    search_.setColour(juce::TextEditor::highlightColourId, t.selection());
    search_.setColour(juce::TextEditor::highlightedTextColourId, t.stateText(ControlState::Selected));
    search_.setColour(juce::TextEditor::outlineColourId, t.outline());
    search_.setColour(juce::TextEditor::focusedOutlineColourId, t.focusRing());
    search_.setColour(juce::CaretComponent::caretColourId, t.textPrimary());
    search_.setTextToShowWhenEmpty(tr("app.library.search.hint"), t.textSecondary());
    search_.setIndents(spacing::m, (controlHeight(d) - static_cast<int>(t.uiFont(d).getHeight())) / 2);
    search_.applyFontToAllText(t.uiFont(d));

    const int bar = std::max(12, controlHeight(d) / 3);
    listViewport_.setScrollBarThickness(bar);
    filterViewport_.setScrollBarThickness(bar);
    resized();
    layoutList();
    repaint();
}

void PluginLibraryView::resized()
{
    const auto lm = layoutFor(density(), currentTextScale());
    const auto m = metricsFor(density());
    const int ctrl = lm.ctl;
    const int fh = m.fontHeight;
    const int gap = lm.gap;
    auto area = getLocalBounds().reduced(m.margin);

    // Modo elegir: una línea con el destino («Elegir plugin · Canal 2, hueco 3») sobre las pestañas.
    if (pick_)
    {
        headerTitleArea_ = area.removeFromTop(fh + 8);
        area.removeFromTop(gap / 2);
    }
    else
        headerTitleArea_ = {};

    // Pestañas (hacen de título) y «×» de cerrar a la derecha.
    auto tabs = area.removeFromTop(ctrl);
    area.removeFromTop(gap);
    close_.setBounds(tabs.removeFromRight(ctrl));
    tabs.removeFromRight(gap);
    {
        // WS-083: tres segmentos (Plugins, Plantillas, Fallaron). Cada uno pide su ancho ideal; si no caben, se
        // reparten en proporción a lo que piden.
        WsButton* segments[] = {&tabPlugins_, &tabTemplates_, &tabFailed_};
        int ideal[3];
        int sum = 0;
        for (int i = 0; i < 3; ++i)
        {
            ideal[i] = std::max(ctrl, segments[i]->idealWidth());
            sum += ideal[i];
        }
        const int available = std::max(3 * ctrl, tabs.getWidth() - 2 * gap);
        for (int i = 0; i < 3; ++i)
        {
            const int w = sum <= available ? ideal[i] + (available - sum) / 3
                                           : std::max(ctrl, ideal[i] * available / std::max(1, sum));
            segments[i]->setBounds(i == 2 ? tabs : tabs.removeFromLeft(w));
            if (i < 2)
                tabs.removeFromLeft(gap);
        }
    }

    // Búsqueda; «Quitar filtros» a su derecha mientras haya filtros.
    auto searchRow = area.removeFromTop(ctrl);
    area.removeFromTop(gap);
    if (clearFilters_.isVisible())
    {
        clearFilters_.setBounds(searchRow.removeFromRight(std::max(clearFilters_.idealWidth(), ctrl)));
        searchRow.removeFromRight(gap);
    }
    else
        clearFilters_.setBounds(searchRow.removeFromRight(0));
    clearSearch_.setBounds(searchRow.removeFromRight(ctrl));
    search_.setBounds(searchRow);

    // Fila compacta de chips con «Filtros (n)».
    filterRowArea_ = area.removeFromTop(ctrl);
    area.removeFromTop(gap);
    layoutCompactRow(filterRowArea_);

    // Pie: progreso, estado y botones. Los botones caben en una fila o pasan a dos.
    const int progressH = 8;
    const int lineH = fh + 4;
    const int innerW = std::max(0, area.getWidth() - 2 * (gap + 2));
    const int cancelW = std::max(cancel_.idealWidth(), ctrl);
    const int scanW = std::max(scan_.idealWidth(), ctrl);
    const int allW = std::max(scanAll_.idealWidth(), ctrl);
    const int foldersW = std::max(folders_.idealWidth(), ctrl);
    const int groupW = std::max(cancelW, scanW + gap + allW);
    const bool oneRow = foldersW + gap + groupW <= innerW;
    const int rows = oneRow ? 1 : 2;
    const int scanH = gap + progressH + gap + lineH + gap + rows * ctrl + (rows - 1) * gap + gap;
    scanArea_ = area.removeFromBottom(scanH);
    area.removeFromBottom(gap);
    {
        auto inner = scanArea_.reduced(gap + 2, gap);
        progressArea_ = inner.removeFromTop(progressH);
        inner.removeFromTop(gap);
        scanTextArea_ = inner.removeFromTop(lineH);
        inner.removeFromTop(gap);
        auto first = inner.removeFromTop(ctrl);
        auto groupRow = first;
        juce::Rectangle<int> foldersRow;
        if (oneRow)
            foldersRow = first;
        else
        {
            inner.removeFromTop(gap);
            foldersRow = inner.removeFromTop(ctrl);
        }
        folders_.setBounds(foldersRow.removeFromLeft(oneRow ? foldersW : foldersRow.getWidth()));
        auto right = groupRow.removeFromRight(groupW);
        // Cancelar comparte sitio con Escanear / Escanear todo: nunca se ven a la vez.
        auto idle = right;
        cancel_.setBounds(right.removeFromRight(cancelW));
        scan_.setBounds(idle.removeFromLeft(scanW));
        idle.removeFromLeft(gap);
        scanAll_.setBounds(idle.removeFromLeft(allW));
    }

    // Panel de filtros (dentro del cajón, sobre la lista). Los chips se reparten siempre, con el panel plegado o no,
    // para que midan lo que toca en cualquier densidad.
    const int panelContentW = std::max(0, area.getWidth() - std::max(12, ctrl / 3));
    const int panelContentH = layoutFilters(panelContentW);
    if (filtersOpen_)
    {
        // El panel nunca se come más de la mitad del espacio restante: la lista conserva sitio para sus tarjetas.
        const int panelH = std::min(panelContentH, std::max(ctrl, area.getHeight() / 2));
        filterViewport_.setBounds(area.removeFromTop(panelH));
        area.removeFromTop(gap);
        filterViewport_.setVisible(true);
        filterContent_.setSize(filterViewport_.getMaximumVisibleWidth(), panelContentH);
    }
    else
    {
        filterViewport_.setVisible(false);
        filterContent_.setSize(panelContentW, panelContentH);
    }

    listViewport_.setBounds(area);
    layoutList();
    if (panel_)
        panel_->setBounds(getLocalBounds()); // WS-083
    entry_.setBounds(getLocalBounds());
}

bool PluginLibraryView::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (collectionPanelOpen())
            closeCollectionPanel();
        else if (entry_.isOpen())
            entry_.cancel();
        else if (filtersOpen_)
            setFiltersOpen(false);
        else if (onClose)
            onClose();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Lista de tarjetas y vista previa
// ---------------------------------------------------------------------------------------------------------------------
void PluginLibraryView::layoutList()
{
    if (layingOutList_)
        return; // la respuesta síncrona de una miniatura vuelve a avisar: el layout en curso ya la recoge
    layingOutList_ = true;
    struct ResetLayout
    {
        bool& flag;
        ~ResetLayout()
        {
            flag = false;
        }
    } resetLayout{layingOutList_};
    const int viewW = std::max(0, listViewport_.getWidth() - listViewport_.getScrollBarThickness());
    const int viewH = listViewport_.getMaximumVisibleHeight();
    const int n = rowCount();
    rowTops_.assign(static_cast<std::size_t>(n) + 1, 0);
    previewHeight_ = 0;
    previewArea_ = {};
    previewThumbArea_ = {}; // WS-093
    previewThumb_ = {};
    previewThumbPayload_ = nullptr;
    previewBlocks_.clear();
    missingRowAreas_.clear();
    missingCaptionArea_ = {};
    int y = 0;
    if (tab_ == Tab::Plugins)
    {
        const int cardH = rowHeight();
        const int gap = cardGap();
        for (int i = 0; i < n; ++i)
        {
            rowTops_[static_cast<std::size_t>(i)] = y;
            y += cardH;
            if (i == selectedRow_)
            {
                previewHeight_ = layoutPreview(y, viewW);
                y += previewHeight_;
            }
            y += gap;
        }
        layoutMissingRows(viewW, y);
    }
    else if (tab_ == Tab::Templates)
    {
        layoutTemplateRows(viewW, y);
        for (int i = 0; i < n; ++i)
            rowTops_[static_cast<std::size_t>(i)] = templateRows_[static_cast<std::size_t>(i)].area.getY();
    }
    else
    {
        const int h = failedRowHeight();
        for (int i = 0; i < n; ++i)
        {
            rowTops_[static_cast<std::size_t>(i)] = y;
            y += h;
        }
    }
    rowTops_[static_cast<std::size_t>(n)] = y;
    if (selectedRow_ < 0 || tab_ != Tab::Plugins)
    {
        // Sin vista previa: los botones del detalle no se ven.
        choose_.setBounds({});
        chooseStay_.setBounds({});
        cancelInsert_.setBounds({});
        previewCollection_.setBounds({});
        for (auto& b : targetButtons_)
            b->setBounds({});
    }
    content_.setSize(viewW, std::max(y, viewH));
    syncCards();
    content_.repaint();
}

int PluginLibraryView::layoutPreview(int top, int width)
{
    const auto* p = selectedPlugin();
    if (p == nullptr)
        return 0;
    refreshKeyChips();
    const auto lm = layoutFor(density(), currentTextScale());
    const auto m = metricsFor(density());
    const auto& t = theme();
    const int fh = m.fontHeight;
    const int ctrl = lm.ctl;
    const int gap = lm.gap;
    const int inset = 2; // la vista previa queda pegada a su tarjeta
    const int pad = gap + 2;
    const int x0 = inset + pad;
    const int innerW = std::max(1, width - 2 * (inset + pad));
    const auto body = t.uiFont(density());
    const auto strong = t.uiFont(density(), true);
    const int lineH = fh + 4;
    int y = top + 2 + pad;

    // WS-093: miniatura grande del catálogo (misma caché y mismo origen que la tarjeta; otra anchura, bajo demanda).
    previewThumbArea_ = {};
    previewThumb_ = {};
    previewThumbPayload_ = nullptr;
    if (showThumbnails_ && library_.catalogThumbnailRevision(p->ref) != 0)
    {
        requestThumbnail(*p, thumbnailRequestWidth(innerW));
        previewThumbPayload_ = library_.catalogThumbnail(p->ref);
        const auto image = thumbs_.imageFor(cacheKeyOf(p->ref), previewThumbPayload_);
        if (image.isValid() && image.getWidth() > 0 && image.getHeight() > 0)
        {
            int w = innerW;
            int h = std::max(1, innerW * image.getHeight() / image.getWidth());
            const int maxH = 4 * ctrl;
            if (h > maxH)
            {
                w = std::max(1, w * maxH / h);
                h = maxH;
            }
            previewThumb_ = image;
            previewThumbArea_ = {x0 + (innerW - w) / 2, y, w, h};
            y += h + gap / 2;
        }
    }

    const auto block = [&](const juce::String& text, int colour, bool bold)
    {
        const int h = wrappedHeight(bold ? strong : body, text, innerW);
        previewBlocks_.push_back({{x0, y, innerW, h}, text, colour, bold});
        y += h + gap / 2;
    };

    // Parámetros clave (WS-074): chips con los nombres o «sin perfil».
    block(tr("app.library.preview.keyParams"), 1, true);
    previewPills_.clear();
    if (keyChips_.labels.empty())
        block(tr("app.library.preview.noProfile"), 1, false);
    else
    {
        int x = x0;
        const int pillH = fh + 8;
        for (const auto& label : keyChips_.labels)
        {
            const auto text = fromStd(label);
            const int w = std::min(innerW, textWidth(body, text) + 20);
            if (x > x0 && x + w > x0 + innerW)
            {
                x = x0;
                y += pillH + gap / 2;
            }
            previewPills_.push_back({{x, y, w, pillH}, text});
            x += w + gap / 2;
        }
        y += pillH + gap / 2;
    }

    // Latencia a la tasa actual y la cuenta del presupuesto (WS-048).
    block(tr("app.library.preview.latency",
             {{"detail", std::string_view(latencyDetailText(*p, rack_.state().sampleRate))}}),
          0, false);
    if (showMode_)
        block(tr("app.library.preview.showBlocked"), 2, true);
    else if (limitReached_)
        block(tr("app.library.preview.limit"), 2, true);
    else if (check_.exceeds)
    {
        block(fromStd(insertWarningText(check_)), 2, true);
        block(fromStd(insertPreviewText(check_)), 2, false);
    }
    else if (const auto preview = insertPreviewText(check_); !preview.empty())
        block(fromStd(preview), 1, false);

    // Acciones.
    y += gap / 2;
    const bool chooseShown = pick_ || confirming_;
    if (!pick_)
    {
        const int capW = textWidth(strong, tr("app.library.addTo.caption"));
        targetCaptionArea_ = {x0, y, std::min(innerW, capW + 4), lineH};
        y += lineH + 2;
        int x = x0;
        for (auto& b : targetButtons_)
        {
            const int w = std::min(innerW, std::max(ctrl, b->idealWidth()));
            if (x > x0 && x + w > x0 + innerW)
            {
                x = x0;
                y += ctrl + gap / 2;
            }
            b->setBounds(x, y, w, ctrl);
            x += w + gap / 2;
        }
        if (!targetButtons_.empty())
            y += ctrl + gap;
    }
    else
        targetCaptionArea_ = {};
    // WS-083: «Colección…» (añadir o quitar el plugin de una colección del usuario).
    previewCollection_.setBounds(x0, y, std::min(innerW, std::max(ctrl, previewCollection_.idealWidth())), ctrl);
    y += ctrl + gap / 2;
    if (confirming_)
    {
        cancelInsert_.setBounds(x0, y, innerW, ctrl);
        y += ctrl + gap / 2;
    }
    else
        cancelInsert_.setBounds({});
    if (chooseShown)
    {
        choose_.setBounds(x0, y, innerW, ctrl);
        y += ctrl + gap / 2;
    }
    else
        choose_.setBounds({});
    if (chooseShown && pick_ && !pick_->replace.isValid() && !pick_->newEffectBus) // WS-113
    {
        chooseStay_.setBounds(x0, y, innerW, ctrl);
        y += ctrl + gap / 2;
    }
    else
        chooseStay_.setBounds({});
    y += pad - gap / 2;
    previewArea_ = {inset, top + 2, std::max(0, width - 2 * inset), y - top - 2};
    return y - top;
}

void PluginLibraryView::updateCardModel(int row, LibraryCard& card)
{
    const auto* p = rowPlugin(row);
    if (p == nullptr)
        return;
    LibraryCardModel model;
    model.name = p->ref.name;
    model.meta = libraryCardMeta(*p);
    model.format = std::string(toString(p->ref.format));
    model.vendor = p->ref.vendor;
    const auto ms = pluginLatencyMs(*p);
    model.latencyMs = ms.value_or(-1.0);
    model.exceeds = latencyExceedsBudget(*p, budgetMs_);
    model.favorite = prefs_.isFavorite(keyOf(p->ref));
    model.selected = row == selectedRow_;
    model.family = pluginFamily(p->category, p->ref.name);
    model.thumbnail = thumbnailFor(*p);
    card.setShowMode(showMode_);
    card.setDragging(row == draggedRow_);
    card.setModel(std::move(model));
}

juce::Image PluginLibraryView::thumbnailFor(const PluginDescription& plugin)
{
    if (!showThumbnails_)
        return {};
    const auto revision = library_.catalogThumbnailRevision(plugin.ref);
    if (revision == 0)
        return {};
    requestThumbnail(plugin, thumbnailRequestWidth(layoutFor(density(), currentTextScale()).thumbWidth));
    return thumbs_.imageFor(cacheKeyOf(plugin.ref), library_.catalogThumbnail(plugin.ref));
}

void PluginLibraryView::requestThumbnail(const PluginDescription& plugin, int width)
{
    const auto revision = library_.catalogThumbnailRevision(plugin.ref);
    if (revision == 0)
        return;
    const auto key = requestKeyOf(plugin.ref);
    const auto it = thumbRequested_.find(key);
    if (it != thumbRequested_.end() && it->second.first == revision && it->second.second >= width)
        return;
    // Se anota antes de pedir: la respuesta avisa al oyente de la biblioteca y vuelve a pasar por aquí.
    const auto previous = it != thumbRequested_.end() ? std::optional(it->second) : std::nullopt;
    thumbRequested_[key] = {revision, width};
    if (library_.requestCatalogThumbnail(plugin.ref, width) != CommandResult::Ok)
    {
        if (previous)
            thumbRequested_[key] = *previous;
        else
            thumbRequested_.erase(key);
    }
}

void PluginLibraryView::syncCards()
{
    if (syncingCards_)
        return;
    syncingCards_ = true;
    struct Reset
    {
        bool& flag;
        ~Reset()
        {
            flag = false;
        }
    } reset{syncingCards_};

    if (tab_ != Tab::Plugins || rows_.empty())
    {
        cards_.clear();
        return;
    }
    const int n = static_cast<int>(rows_.size());
    const int viewTop = listViewport_.getViewPositionY();
    const int viewBottom = viewTop + listViewport_.getMaximumVisibleHeight();
    int first = 0;
    while (first + 1 < n && rowTops_[static_cast<std::size_t>(first) + 1] <= viewTop)
        ++first;
    int last = first;
    while (last + 1 < n && rowTops_[static_cast<std::size_t>(last) + 1] < viewBottom)
        ++last;
    first = std::max(0, first - 1);
    last = std::min(n - 1, last + 1);

    for (auto it = cards_.begin(); it != cards_.end();)
    {
        if (it->first < first || it->first > last)
            it = cards_.erase(it);
        else
            ++it;
    }
    const int cardH = rowHeight();
    for (int row = first; row <= last; ++row)
    {
        auto& slot = cards_[row];
        if (!slot)
        {
            slot = std::make_unique<LibraryCard>();
            slot->setStyle(theme().mode(), density(), currentTextScale());
            help::set(*slot, "library.card");
            auto* raw = slot.get();
            slot->onSelect = [this, row] { selectRow(row == selectedRow_ ? -1 : row); };
            slot->onToggleFavorite = [this, row] { toggleFavoriteRow(row); };
            slot->onDragStart = [this, row](const juce::MouseEvent& e) { beginDragRow(row, e); };
            slot->onDragBlocked = [this] { say(tr("app.library.msg.dragBlocked"), NoticeClass::CommandError); };
            content_.addAndMakeVisible(*raw);
        }
        slot->setBounds(0, rowTops_[static_cast<std::size_t>(row)], content_.getWidth(), cardH);
        updateCardModel(row, *slot);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Pintado
// ---------------------------------------------------------------------------------------------------------------------
PluginLibraryView::EmptyText PluginLibraryView::emptyText() const
{
    if (rowCount() > 0 || (tab_ == Tab::Plugins && !missingItems_.empty()))
        return {}; // WS-083: los plugins no instalados de la colección también son filas
    if (tab_ == Tab::Failed)
        return {tr("app.library.empty.failed"), {}};
    if (tab_ == Tab::Templates)
    {
        if (templates_ == nullptr)
            return {tr("app.library.empty.templatesUnavailable"), {}};
        if (templates_->templates().empty())
            return {tr("app.library.empty.templatesNone.title"), tr("app.library.empty.templatesNone.hint")};
        return {tr("app.library.empty.templatesNoMatch"), {}};
    }
    if (!filter_.collection.empty() && missingItems_.empty())
        if (const auto* collection = prefs_.findCollection(filter_.collection);
            collection != nullptr && collection->items.empty())
            return {tr("app.library.empty.collection.title"), tr("app.library.empty.collection.hint")};
    if (totalPlugins() == 0)
    {
        if (scanner_.running)
            return {tr("app.library.empty.scanning"), {}};
        return {tr("app.library.empty.noPlugins.title"), tr("app.library.empty.noPlugins.hint")};
    }
    if (filter_.favoritesOnly && prefs_.favorites().empty())
        return {tr("app.library.empty.favorites.title"), tr("app.library.empty.favorites.hint")};
    if (filter_.recentOnly && prefs_.recent().empty())
        return {tr("app.library.empty.recent"), {}};
    return {tr("app.library.empty.noMatch.title"), tr("app.library.empty.noMatch.hint")};
}

juce::String PluginLibraryView::emptyMessage() const
{
    // Título y pista son dos frases completas: se unen con un salto de línea.
    const auto text = emptyText();
    return text.hint.isEmpty() ? text.title : text.title + "\n" + text.hint;
}

void PluginLibraryView::paintEmpty(juce::Graphics& g) const
{
    const auto text = emptyText();
    if (text.title.isEmpty())
        return;
    const auto& t = theme();
    const auto bounds =
        content_.getLocalBounds().withHeight(listViewport_.getMaximumVisibleHeight()).reduced(spacing::l);
    juce::StringArray lines;
    lines.add(text.title);
    if (text.hint.isNotEmpty())
        lines.add(text.hint);
    const int fh = metricsFor(density()).fontHeight;
    const int lineH = fh + 8;
    int y = bounds.getCentreY() - static_cast<int>(lines.size()) * lineH / 2;
    for (int i = 0; i < lines.size(); ++i)
    {
        g.setColour(i == 0 ? t.textPrimary() : t.textSecondary());
        g.setFont(t.uiFont(density(), i == 0));
        g.drawFittedText(lines[i], {bounds.getX(), y, bounds.getWidth(), lineH}, juce::Justification::centred, 1);
        y += lineH;
    }
}

void PluginLibraryView::paintFailedRow(juce::Graphics& g, int row, juce::Rectangle<int> area) const
{
    const auto& t = theme();
    const auto d = density();
    const auto m = metricsFor(d);
    const int lineH = m.fontHeight + 4;
    const int top = area.getY() + (area.getHeight() - 2 * lineH) / 2;
    const auto warningColour = t.warnText();
    const auto* e = rowFailure(row);
    if (e == nullptr)
        return;
    g.setColour(t.outline().withAlpha(0.5f));
    g.fillRect(area.getX(), area.getBottom() - 1, area.getWidth(), 1);
    const int width = area.getWidth();
    const int hit = std::max(retryHitWidth(), starHitWidth());
    const juce::Rectangle<int> pill(area.getX() + width - hit + spacing::xs, area.getY() + 4, hit - 2 * spacing::xs,
                                    area.getHeight() - 8);
    const auto r = pill.toFloat();
    g.setColour(t.surfaceRaised());
    g.fillRoundedRectangle(r, theme().cornerRadius());
    g.setColour(t.outline());
    g.drawRoundedRectangle(r, theme().cornerRadius(), 1.0f);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(d, true));
    g.drawFittedText(tr("app.library.button.retry"), pill, juce::Justification::centred, 1);

    const int textX = area.getX() + spacing::m;
    const int right = pill.getX() - spacing::s;
    const auto reason = fromStd(describeBlacklistReason(e->reason));
    const auto reasonFont = t.uiFont(d);
    const int reasonW = std::min(textWidth(reasonFont, reason) + spacing::s, std::max(0, (right - textX) / 2));
    g.setColour(warningColour);
    g.setFont(reasonFont);
    g.drawFittedText(reason, {right - reasonW, top, reasonW, lineH}, juce::Justification::centredRight, 1);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(d, true));
    g.drawFittedText(fromStd(fileNameOf(e->path)),
                     {textX, top, std::max(0, right - reasonW - textX - spacing::s), lineH},
                     juce::Justification::centredLeft, 1);
    const auto mono = t.monoFont(d);
    g.setColour(t.textSecondary());
    g.setFont(mono);
    g.drawText(ellipsizeMiddle(mono, fromStd(e->path), std::max(0, right - textX)), textX, top + lineH,
               std::max(0, right - textX), lineH, juce::Justification::centredLeft, false);
}

void PluginLibraryView::paintPreview(juce::Graphics& g) const
{
    if (previewArea_.isEmpty())
        return;
    const auto& t = theme();
    const auto d = density();
    const float radius = theme().cornerRadius();
    g.setColour(t.surfaceRaised());
    g.fillRoundedRectangle(previewArea_.toFloat(), radius);
    g.setColour(t.outline());
    g.drawRoundedRectangle(previewArea_.toFloat().reduced(0.5f), radius, 1.0f);

    if (previewThumb_.isValid() && !previewThumbArea_.isEmpty())
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip.addRoundedRectangle(previewThumbArea_.toFloat(), radius);
        g.reduceClipRegion(clip);
        g.drawImage(previewThumb_, previewThumbArea_.toFloat(), juce::RectanglePlacement::centred);
    }
    const auto warning = t.warnText();
    for (const auto& b : previewBlocks_)
    {
        const auto colour = b.colour == 0 ? t.textPrimary() : (b.colour == 1 ? t.textSecondary() : warning);
        layoutText(t.uiFont(d, b.strong), b.text, colour, b.area.getWidth()).draw(g, b.area.toFloat());
    }
    // Chips de parámetros clave: pastillas con contorno, informativas.
    for (const auto& pill : previewPills_)
    {
        const auto r = pill.area.toFloat().reduced(0.5f);
        g.setColour(t.surface());
        g.fillRoundedRectangle(r, t.cornerRadius());
        g.setColour(t.outline());
        g.drawRoundedRectangle(r, t.cornerRadius(), t.hairline());
        g.setColour(t.textPrimary());
        g.setFont(t.uiFont(d));
        g.drawFittedText(pill.text, pill.area.reduced(8, 0), juce::Justification::centred, 1);
    }
    if (!targetCaptionArea_.isEmpty())
    {
        console::drawHeader(g, t, d, tr("app.library.addTo.caption"), targetCaptionArea_);
    }
}

void PluginLibraryView::paintList(juce::Graphics& g) const
{
    const auto& t = theme();
    g.fillAll(t.surface());
    if (tab_ == Tab::Failed)
    {
        const int h = failedRowHeight();
        const auto clip = g.getClipBounds();
        const int first = std::max(0, clip.getY() / std::max(1, h));
        const int last = std::min(static_cast<int>(blacklist_.size()) - 1, clip.getBottom() / std::max(1, h));
        for (int row = first; row <= last; ++row)
            paintFailedRow(g, row, {0, rowTops_[static_cast<std::size_t>(row)], content_.getWidth(), h});
    }
    else if (tab_ == Tab::Templates)
        paintTemplateRows(g);
    else
    {
        paintPreview(g);
        paintMissingRows(g);
    }
    paintEmpty(g);
}

void PluginLibraryView::paintCaptions(juce::Graphics& g) const
{
    const auto& t = theme();
    for (const auto& c : captions_)
        console::drawHeader(g, t, density(), c.text, c.area);
}

void PluginLibraryView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll(t.surface());
    // Borde izquierdo del cajón.
    g.setColour(t.outline());
    g.fillRect(0, 0, 1, getHeight());

    if (pick_)
    {
        g.setColour(t.textPrimary());
        g.setFont(t.uiFont(density(), true));
        const auto title = pick_->replace.isValid() ? tr("app.library.pickTitle.replace")
                           : pick_->newEffectBus    ? tr("app.library.pickTitle.newBus")
                                                    : tr("app.library.pickTitle.choose");
        const int titleW = textWidth(t.uiFont(density(), true), title) + spacing::s;
        g.drawFittedText(title, headerTitleArea_.withWidth(titleW), juce::Justification::centredLeft, 1);
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(targetText(), headerTitleArea_.withTrimmedLeft(titleW), juce::Justification::centredLeft, 1);
    }
    paintScanBar(g);
}

void PluginLibraryView::paintScanBar(juce::Graphics& g) const
{
    const auto& t = theme();
    const auto d = density();
    const float radius = theme().cornerRadius();
    g.setColour(t.surfaceRaised());
    g.fillRoundedRectangle(scanArea_.toFloat(), radius);
    g.setColour(t.outline());
    g.drawRoundedRectangle(scanArea_.toFloat().reduced(0.5f), radius, 1.0f);

    // Barra estática: se rellena según el avance, sin animación en reposo.
    g.setColour(Theme::colour(t.palette().meterBackground));
    g.fillRoundedRectangle(progressArea_.toFloat(), theme().cornerRadius());
    if (scanner_.running)
    {
        auto fill = progressArea_;
        fill.setWidth(static_cast<int>(static_cast<double>(progressArea_.getWidth()) * scanFraction(scanner_)));
        g.setColour(t.selection());
        g.fillRoundedRectangle(fill.toFloat(), theme().cornerRadius());
    }

    // Una línea: «Escaneando 12 de 140…  ·  8 %» mientras escanea; si no, el resumen del último escaneo (o el aviso de
    // SHOW, que pesa más en directo).
    juce::String line;
    bool warn = false;
    if (scanner_.running)
    {
        line = fromStd(describeScanProgress(scanner_));
        if (scanner_.filesTotal > 0)
            line += u("  ·  ") + juce::String::fromUTF8(formatPercentText(scanFraction(scanner_)).c_str());
    }
    else if (showMode_)
    {
        line = tr("app.library.scan.showActive");
        warn = true;
    }
    else
        line =
            scanner_.lastSummary ? fromStd(describeScanSummary(*scanner_.lastSummary)) : tr("app.library.scan.never");
    g.setColour(warn ? t.warnText() : t.textPrimary());
    g.setFont(t.uiFont(d, true));
    g.drawFittedText(line, scanTextArea_, juce::Justification::centredLeft, 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-083: colecciones
// ---------------------------------------------------------------------------------------------------------------------
juce::String PluginLibraryView::collectionButtonText() const
{
    if (!filter_.collection.empty())
        if (const auto* c = prefs_.findCollection(filter_.collection))
        {
            auto name = fromStd(c->name);
            if (name.length() > 14)
                name = name.substring(0, 13) + u("…");
            return name + u(" ▾");
        }
    return tr("app.library.collection.menuButton");
}

void PluginLibraryView::collectionsChanged()
{
    if (!filter_.collection.empty() && prefs_.findCollection(filter_.collection) == nullptr)
        filter_.collection.clear();
    collectionsSignature_ = collectionsSignatureOf(prefs_);
    rebuildRows();
    syncChips();
    updateButtons();
    resized();
    repaint();
}

void PluginLibraryView::selectCollection(const std::string& id)
{
    filter_.collection = prefs_.findCollection(id) != nullptr ? id : std::string{};
    applyFilterChange();
    resized();
}

void PluginLibraryView::showPanel(const juce::String& title, std::vector<ChoiceEntry> entries,
                                  const juce::String& message)
{
    if (!panel_)
    {
        panel_ = std::make_unique<ChainChoicePanel>();
        panel_->setStyle(theme(), density());
        panel_->onChoose = [this](const std::string& id) { chooseCollectionEntry(id); };
        panel_->onCancel = [this] { closeCollectionPanel(); };
        addChildComponent(*panel_);
    }
    const auto m = metricsFor(density());
    panel_->setContent(title, std::move(entries), {m.margin, filterRowArea_.getBottom()}, message);
    panel_->setBounds(getLocalBounds());
    panel_->setVisible(true);
    panel_->toFront(false);
    entry_.toFront(false);
}

bool PluginLibraryView::collectionPanelOpen() const
{
    return panel_ != nullptr && panel_->isVisible();
}

void PluginLibraryView::closeCollectionPanel()
{
    if (panel_)
        panel_->setVisible(false);
    panelKind_ = PanelKind::None;
}

void PluginLibraryView::openCollectionMenu()
{
    std::vector<ChoiceEntry> entries;
    const auto& catalog = library_.catalog();
    entries.push_back({"col-all",
                       std::string(filter_.collection.empty() ? "✓  " : "") + i18n::tr("app.library.collection.all"),
                       true, false, false});
    for (const auto& c : prefs_.collections())
        entries.push_back({"col:" + c.id,
                           std::string(filter_.collection == c.id ? "✓  " : "") + collectionLabel(c, catalog), true,
                           false, false});
    ChoiceEntry separator;
    separator.separator = true;
    entries.push_back(separator);
    entries.push_back({"col-manage", i18n::tr("app.library.collection.manage"), true, false, false});
    panelKind_ = PanelKind::FilterMenu;
    showPanel(tr("app.library.collection.menuTitle"), std::move(entries),
              prefs_.collections().empty() ? tr("app.library.collection.menuNone") : juce::String());
}

void PluginLibraryView::openCollectionPicker()
{
    const auto* plugin = selectedPlugin();
    if (plugin == nullptr || tab_ != Tab::Plugins)
    {
        say(tr("app.library.msg.pickPlugin"), NoticeClass::CommandError);
        return;
    }
    const auto key = keyOf(plugin->ref);
    std::vector<ChoiceEntry> entries;
    for (const auto& c : prefs_.collections())
    {
        const bool member = prefs_.inCollection(c.id, key);
        entries.push_back({"pick:" + c.id,
                           member ? i18n::tr("app.library.collection.pickRemove", {{"name", std::string_view(c.name)}})
                                  : i18n::tr("app.library.collection.pickAdd", {{"name", std::string_view(c.name)}}),
                           true, false, false});
    }
    ChoiceEntry separator;
    separator.separator = true;
    if (!entries.empty())
        entries.push_back(separator);
    entries.push_back({"pick-new", i18n::tr("app.library.collection.new"), true, false, false});
    panelKind_ = PanelKind::PluginPicker;
    showPanel(fromStd(plugin->ref.name), std::move(entries),
              prefs_.collections().empty() ? tr("app.library.collection.pickerNone") : juce::String());
}

bool PluginLibraryView::chooseCollectionEntry(const std::string& id)
{
    if (!collectionPanelOpen())
        return false;
    const auto& entries = panel_->entries();
    if (std::none_of(entries.begin(), entries.end(),
                     [&id](const ChoiceEntry& e) { return !e.separator && e.id == id; }))
        return false;
    const auto kind = panelKind_;
    closeCollectionPanel();
    if (kind == PanelKind::FilterMenu)
    {
        if (id == "col-all")
            selectCollection({});
        else if (id == "col-manage")
        {
            if (onCollectionsRequested)
                onCollectionsRequested();
        }
        else if (id.compare(0, 4, "col:") == 0)
        {
            const auto collection = id.substr(4);
            selectCollection(filter_.collection == collection ? std::string{} : collection);
        }
        return true;
    }
    const auto* plugin = selectedPlugin();
    if (plugin == nullptr)
        return true;
    const auto key = keyOf(plugin->ref);
    const auto name = plugin->ref.name;
    if (id == "pick-new")
    {
        openNewCollectionEntry(key, name);
        return true;
    }
    if (id.compare(0, 5, "pick:") == 0)
    {
        const auto collection = id.substr(5);
        const auto* found = prefs_.findCollection(collection);
        if (found == nullptr)
            return true;
        const auto collectionName = found->name;
        const bool member = prefs_.inCollection(collection, key);
        if (member)
            prefs_.removeFromCollection(collection, key);
        else
            prefs_.addToCollection(collection, key, name);
        collectionsChanged();
        if (onResult)
            onResult(CommandResult::Ok,
                     member ? tr("app.library.collection.removed",
                                 {{"name", std::string_view(name)}, {"collection", std::string_view(collectionName)}})
                            : tr("app.library.collection.added",
                                 {{"name", std::string_view(name)}, {"collection", std::string_view(collectionName)}}));
    }
    return true;
}

void PluginLibraryView::openNewCollectionEntry(const std::optional<PluginKey>& addPlugin, const std::string& pluginName)
{
    TextEntryPanel::Config config;
    config.title = tr("app.library.collection.newTitle");
    config.summary =
        addPlugin ? tr("app.library.collection.newSummary", {{"name", std::string_view(pluginName)}}) : juce::String();
    config.nameLabel = tr("app.library.collection.nameLabel");
    config.confirmText = tr("app.library.collection.create");
    entry_.onSubmit = [this, addPlugin, pluginName](const juce::String& name, const juce::String&) -> juce::String
    {
        std::string id;
        const auto result = prefs_.createCollection(name.toStdString(), &id);
        if (result != CollectionResult::Ok)
            return fromStd(describeCollectionResult(result));
        if (addPlugin)
            prefs_.addToCollection(id, *addPlugin, pluginName);
        collectionsChanged();
        if (onResult)
            onResult(CommandResult::Ok,
                     tr("app.library.collection.created", {{"name", std::string_view(name.trim().toStdString())}}));
        return {};
    };
    entry_.onCancel = {};
    entry_.setBounds(getLocalBounds());
    entry_.open(config);
}

void PluginLibraryView::removeMissingRow(int index)
{
    if (index < 0 || index >= static_cast<int>(missingItems_.size()))
        return;
    const auto item = missingItems_[static_cast<std::size_t>(index)];
    prefs_.removeFromCollection(filter_.collection, item.key);
    collectionsChanged();
    if (onResult)
        onResult(CommandResult::Ok, tr("app.library.collection.removedMissing",
                                       {{"name", std::string_view(item.name.empty() ? item.key.uid : item.name)}}));
}

void PluginLibraryView::layoutMissingRows(int viewW, int& y)
{
    missingRowAreas_.clear();
    missingCaptionArea_ = {};
    if (missingItems_.empty())
        return;
    const auto lm = layoutFor(density(), currentTextScale());
    const int lineH = metricsFor(density()).fontHeight + 4;
    const int pad = lm.gap + 2;
    y += lm.gap / 2;
    missingCaptionArea_ = {pad, y, std::max(1, viewW - 2 * pad), lineH + 4};
    y += lineH + 8;
    const int h = failedRowHeight();
    for (std::size_t i = 0; i < missingItems_.size(); ++i)
    {
        missingRowAreas_.push_back({0, y, viewW, h});
        y += h;
    }
}

void PluginLibraryView::paintMissingRows(juce::Graphics& g) const
{
    if (missingRowAreas_.empty())
        return;
    const auto& t = theme();
    const auto d = density();
    console::drawHeader(g, t, d,
                        tr("app.library.collection.missingHeader", {{"n", static_cast<int>(missingItems_.size())}}),
                        missingCaptionArea_);
    const int lineH = metricsFor(d).fontHeight + 4;
    const auto warning = t.warnText();
    for (std::size_t i = 0; i < missingRowAreas_.size(); ++i)
    {
        const auto& area = missingRowAreas_[i];
        const auto& item = missingItems_[i];
        g.setColour(t.outline().withAlpha(0.5f));
        g.fillRect(area.getX(), area.getBottom() - 1, area.getWidth(), 1);
        const int hit = std::max(retryHitWidth(), starHitWidth());
        const juce::Rectangle<int> pill(area.getRight() - hit + spacing::xs, area.getY() + 4, hit - 2 * spacing::xs,
                                        area.getHeight() - 8);
        const auto r = pill.toFloat();
        g.setColour(t.surfaceRaised());
        g.fillRoundedRectangle(r, theme().cornerRadius());
        g.setColour(t.outline());
        g.drawRoundedRectangle(r, theme().cornerRadius(), 1.0f);
        g.setColour(t.textPrimary());
        g.setFont(t.uiFont(d, true));
        g.drawFittedText(tr("app.library.button.remove"), pill, juce::Justification::centred, 1);

        const int textX = area.getX() + spacing::m;
        const int right = pill.getX() - spacing::s;
        const int top = area.getY() + (area.getHeight() - 2 * lineH) / 2;
        g.setColour(t.textSecondary()); // en gris: no está instalado
        g.setFont(t.uiFont(d, true));
        g.drawFittedText(fromStd(item.name.empty() ? item.key.uid : item.name),
                         {textX, top, std::max(0, right - textX), lineH}, juce::Justification::centredLeft, 1);
        g.setColour(warning);
        g.setFont(t.uiFont(d));
        g.drawFittedText(
            tr("app.library.collection.missingRow", {{"format", std::string_view(toString(item.key.format))}}),
            {textX, top + lineH, std::max(0, right - textX), lineH}, juce::Justification::centredLeft, 1);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-083: plantillas (segmento «Plantillas»)
// ---------------------------------------------------------------------------------------------------------------------
void PluginLibraryView::setTemplates(TemplateStore* store)
{
    templates_ = store;
    refreshTemplates();
}

void PluginLibraryView::refreshTemplates()
{
    if (tab_ == Tab::Templates)
        rebuildRows();
    updateButtons();
    resized();
    repaint();
}

const TemplateInfo* PluginLibraryView::templateRow(int index) const
{
    return index >= 0 && index < static_cast<int>(templateRows_.size())
               ? &templateRows_[static_cast<std::size_t>(index)].info
               : nullptr;
}

WsButton* PluginLibraryView::templateApplyButton(int row, int index)
{
    if (row < 0 || row >= static_cast<int>(templateRows_.size()))
        return nullptr;
    auto& buttons = templateRows_[static_cast<std::size_t>(row)].apply;
    return index >= 0 && index < static_cast<int>(buttons.size()) ? buttons[static_cast<std::size_t>(index)].get()
                                                                  : nullptr;
}

int PluginLibraryView::templateApplyButtonCount(int row) const
{
    return row >= 0 && row < static_cast<int>(templateRows_.size())
               ? static_cast<int>(templateRows_[static_cast<std::size_t>(row)].apply.size())
               : 0;
}

void PluginLibraryView::applyTemplateRow(int row, ChannelId channel)
{
    const auto* info = templateRow(row);
    if (info == nullptr || !channel.isValid())
        return;
    if (onApplyTemplate)
        onApplyTemplate(info->name, channel);
}

void PluginLibraryView::rebuildTemplateRows()
{
    // Los botones pueden estar ejecutando su propio onClick (aplicar -> refresh -> reconstruir): se retiran de la
    // jerarquía y se destruyen en el siguiente turno del bucle de mensajes.
    auto retired = std::make_shared<std::vector<std::unique_ptr<WsButton>>>();
    for (auto& row : templateRows_)
        for (auto& b : row.apply)
        {
            content_.removeChildComponent(b.get());
            retired->push_back(std::move(b));
        }
    templateRows_.clear();
    if (!retired->empty())
        juce::MessageManager::callAsync([retired]() mutable { retired->clear(); });
    if (tab_ != Tab::Templates || templates_ == nullptr)
        return;

    std::vector<std::string> words;
    {
        const auto folded = foldText(filter_.query);
        std::size_t i = 0;
        while (i < folded.size())
        {
            while (i < folded.size() && folded[i] == ' ')
                ++i;
            const auto start = i;
            while (i < folded.size() && folded[i] != ' ')
                ++i;
            if (i > start)
                words.push_back(folded.substr(start, i - start));
        }
    }
    for (const auto& info : templates_->templates())
    {
        const auto haystack = foldText(info.name + " " + info.description);
        if (!std::all_of(words.begin(), words.end(),
                         [&](const std::string& w) { return haystack.find(w) != std::string::npos; }))
            continue;
        TemplateRow row;
        row.info = info;
        for (const auto& target : targets_)
        {
            auto b = std::make_unique<WsButton>(fromStd(target.label));
            b->setStyle(theme(), density());
            b->setTitle(tr("app.library.tpl.applyTitle",
                           {{"name", std::string_view(info.name)}, {"channel", std::string_view(target.label)}}));
            b->setAlpha(showMode_ || !target.editable ? kDimmedAlpha + 0.1f : 1.0f);
            help::set(*b, "library.template-apply");
            b->onClick = [this, name = info.name, channel = target.channel]
            {
                if (onApplyTemplate)
                    onApplyTemplate(name, channel);
            };
            content_.addAndMakeVisible(*b);
            row.channels.push_back(target.channel);
            row.apply.push_back(std::move(b));
        }
        templateRows_.push_back(std::move(row));
    }
}

void PluginLibraryView::layoutTemplateRows(int viewW, int& y)
{
    const auto lm = layoutFor(density(), currentTextScale());
    const auto m = metricsFor(density());
    const auto& t = theme();
    const int fh = m.fontHeight;
    const int ctrl = lm.ctl;
    const int gap = lm.gap;
    const int inset = 2;
    const int pad = gap + 2;
    const int x0 = inset + pad;
    const int innerW = std::max(1, viewW - 2 * (inset + pad));
    const auto body = t.uiFont(density());
    const auto strong = t.uiFont(density(), true);
    const int lineH = fh + 4;
    const auto join = [](const std::vector<std::string>& names)
    {
        std::string out;
        for (std::size_t i = 0; i < names.size(); ++i)
            out += (i == 0 ? "" : ", ") + names[i];
        return out;
    };
    for (auto& row : templateRows_)
    {
        row.blocks.clear();
        const int top = y;
        int yy = top + pad;
        const auto block = [&](const juce::String& text, int colour, bool bold)
        {
            const int h = wrappedHeight(bold ? strong : body, text, innerW);
            row.blocks.push_back({{x0, yy, innerW, h}, text, colour, bold});
            yy += h + gap / 2;
        };
        const auto& info = row.info;
        block(fromStd(info.name), 0, true);
        block(fromStd(transferSummary(static_cast<int>(info.plugins.size()), info.latencyMs, info.sampleRate)) +
                  (info.created.empty() ? juce::String() : u("  ·  ") + fromStd(info.created)),
              1, false);
        std::vector<std::string> names;
        for (const auto& p : info.plugins)
            names.push_back(p.name.empty() ? p.key.uid : p.name);
        if (!names.empty())
            block(fromStd(join(names)), 1, false);
        if (!info.description.empty())
            block(fromStd(info.description), 0, false);
        const auto missing = missingTemplatePlugins(info, library_.catalog());
        if (!missing.empty())
            block(tr("app.library.tpl.missing", {{"names", std::string_view(join(missing))}}), 2, true);
        row.captionArea = {x0, yy, std::min(innerW, textWidth(strong, tr("app.library.tpl.applyTo")) + 4), lineH};
        yy += lineH + 2;
        int x = x0;
        for (auto& b : row.apply)
        {
            const int w = std::min(innerW, std::max(ctrl, b->idealWidth()));
            if (x > x0 && x + w > x0 + innerW)
            {
                x = x0;
                yy += ctrl + gap / 2;
            }
            b->setBounds(x, yy, w, ctrl);
            x += w + gap / 2;
        }
        yy += ctrl + pad;
        row.area = {inset, top, std::max(0, viewW - 2 * inset), yy - top};
        y = yy + gap;
    }
}

void PluginLibraryView::paintTemplateRows(juce::Graphics& g) const
{
    const auto& t = theme();
    const auto d = density();
    const float radius = theme().cornerRadius();
    const auto warning = t.warnText();
    for (const auto& row : templateRows_)
    {
        g.setColour(t.surfaceRaised());
        g.fillRoundedRectangle(row.area.toFloat(), radius);
        g.setColour(t.outline());
        g.drawRoundedRectangle(row.area.toFloat().reduced(0.5f), radius, 1.0f);
        for (const auto& b : row.blocks)
        {
            const auto colour = b.colour == 0 ? t.textPrimary() : (b.colour == 1 ? t.textSecondary() : warning);
            layoutText(t.uiFont(d, b.strong), b.text, colour, b.area.getWidth()).draw(g, b.area.toFloat());
        }
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(d, true));
        g.drawFittedText(tr("app.library.tpl.applyTo"), row.captionArea, juce::Justification::centredLeft, 1);
    }
}
} // namespace backlinedsp::ui
