#pragma once

#include "backlinedsp/ui/LibraryCard.h"
#include "backlinedsp/ui/TextEntryPanel.h"
#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/ThumbnailCache.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/LibraryDrawerLogic.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryState.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace backlinedsp::ui
{
class ChainChoicePanel;

// Biblioteca de plugins (WS-033, cajón lateral desde WS-078). Es un panel que entra por la derecha del Rack
// (RackView lo coloca y lo dimensiona; el Rack sigue visible detrás): búsqueda, pestañas Plugins / Fallaron, una fila
// de chips de filtro de alto `ctl` con desbordamiento a «Filtros (n)», la lista de tarjetas de biblioteca (miniatura
// del catálogo o glifo, nombre, «fabricante · familia», latencia con «excede»), la vista previa en línea de la tarjeta
// seleccionada (parámetros clave, latencia y presupuesto, «Añadir a: n · Nombre») y el pie con el escaneo, «Carpetas…»
// y «Escanear». Cada tarjeta es origen de arrastre hacia las tiras del Rack. Sólo habla con IRackSource (lectura de
// estado) e IPluginLibrarySource (catálogo y comandos).
class PluginLibraryView : public WsComponent
{
public:
    enum class Tab
    {
        Plugins,
        Failed,
        Templates ///< WS-083: plantillas de canal (aplicar a un canal)
    };

    /// Destino del modo elegir: canal y hueco 0..n de su cadena. Con `replace` válido es el modo "sustituir slot"
    /// (WS-032): al elegir se envía replacePlugin() y el hueco se conserva.
    struct PickTarget
    {
        ChannelId channel;
        int gap = 0;
        PluginId replace;
        /// WS-203: colocación del plugin nuevo en un canal con ramas (`after` / `parallelWith`); con ella se usa
        /// `addPluginPlaced` (una sola orden) y el hueco se ignora.
        std::optional<PluginPlace> place;
        /// WS-163 (c): «+ Bus de efecto» desde el canal `channel`: tocar un plugin crea el bus y el plugin, sin envío
        /// desde `channel`, en UNA orden (`addBusWithPlugin` con `createSend = false`); el hueco y la colocación se
        /// ignoran, no hay «Añadir y seguir» ni cuenta de latencia (el plugin va a un bus nuevo); el envío nace al
        /// soltar el fader de la fila (ADR-0013 decisión 2).
        bool newEffectBus = false;
    };

    PluginLibraryView(IRackSource& rack, IPluginLibrarySource& library, LibraryPrefs& prefs);
    ~PluginLibraryView() override;

    // ---- WS-083: colecciones y plantillas
    /// Plantillas del usuario para el segmento «Plantillas»; nullptr = sin plantillas (el segmento lo dice).
    void setTemplates(TemplateStore* store);
    /// Vuelve a leer las plantillas (se guardó, renombró o quitó una).
    void refreshTemplates();
    /// Filtra por colección (id; vacío = todos los plugins). Una colección que ya no existe equivale a vacío.
    void selectCollection(const std::string& id);
    /// Chip «Colección ▾»: abre el menú de colecciones (filtrar o «Gestionar…»).
    void openCollectionMenu();
    /// Vista previa › «Colección…»: añadir o quitar el plugin seleccionado de cada colección, o crear una nueva.
    void openCollectionPicker();
    /// Elige una entrada del panel abierto (lo que hace un toque; también las pruebas). false si no existe.
    bool chooseCollectionEntry(const std::string& id);
    void closeCollectionPanel();
    [[nodiscard]] bool collectionPanelOpen() const;
    [[nodiscard]] const ChainChoicePanel* collectionPanel() const noexcept
    {
        return panel_.get();
    }
    TextEntryPanel& entryPanel() noexcept
    {
        return entry_;
    }
    WsButton& collectionButton() noexcept
    {
        return collectionButton_;
    }
    WsButton& previewCollectionButton() noexcept
    {
        return previewCollection_;
    }
    WsButton& templatesTabButton() noexcept
    {
        return tabTemplates_;
    }
    /// Plugins de la colección filtrada que ya no están en el catálogo (gris, «no instalado»), con su «Quitar».
    [[nodiscard]] int missingRowCount() const noexcept
    {
        return static_cast<int>(missingItems_.size());
    }
    [[nodiscard]] const CollectionItem& missingRow(int index) const
    {
        return missingItems_[static_cast<std::size_t>(index)];
    }
    void removeMissingRow(int index);
    /// Segmento «Plantillas»: tarjetas de plantilla (después del filtro de búsqueda) y sus botones «Aplicar a: n ·
    /// Canal».
    [[nodiscard]] int templateRowCount() const noexcept
    {
        return static_cast<int>(templateRows_.size());
    }
    [[nodiscard]] const TemplateInfo* templateRow(int index) const;
    [[nodiscard]] WsButton* templateApplyButton(int row, int index);
    [[nodiscard]] int templateApplyButtonCount(int row) const;
    /// «Aplicar a: n · Canal» de la plantilla `row` (lo que hace un toque).
    void applyTemplateRow(int row, ChannelId channel);

    /// Relee estado del Rack, catálogo, escáner y lista negra. Lo llama el oyente de la fuente.
    void refresh();
    /// Con destino = modo elegir (el botón dice "Elegir"); sin él, modo explorar ("Añadir a: n · Nombre").
    void setPickTarget(std::optional<PickTarget> target);
    const std::optional<PickTarget>& pickTarget() const noexcept
    {
        return pick_;
    }
    /// WS-078: preferencia «Miniaturas» (con No, la tarjeta enseña el glifo y no se piden imágenes).
    void setShowThumbnails(bool show);
    bool showThumbnails() const noexcept
    {
        return showThumbnails_;
    }

    // Acciones: las llaman los botones, las acciones de captura y las pruebas.
    void setQuery(const juce::String& text);
    void toggleFormat(PluginFormatId format);
    void toggleVendor(const std::string& vendor);
    void toggleCategory(const std::string& category);
    void toggleFavoritesFilter();
    void toggleRecentFilter();
    void setMaxLatency(std::optional<double> maxMs); ///< WS-048 (b): tope de latencia en ms; nullopt = cualquiera
    void setSort(LibrarySort sort);                  ///< WS-048 (b)
    void clearFilters();                             ///< conserva el orden
    void showTab(Tab tab);
    void selectRow(int row);                ///< fila de la pestaña activa; -1 quita la selección
    void toggleFavoriteRow(int row);        ///< estrella de la fila (pestaña Plugins)
    void chooseSelected(bool stay = false); ///< "Elegir" / "Añadir": carga el plugin seleccionado. WS-048 (b): si
                                            ///< supera el presupuesto pide confirmación (segunda llamada = confirma).
                                            ///< WS-113 `stay` («Añadir y seguir», sólo en modo elegir y no sustituir):
                                            ///< añade sin cerrar el cajón y el hueco siguiente pasa a ser el de detrás
    void addToChannel(ChannelId channel);   ///< WS-078: «Añadir a: n · Nombre» (otro canal que el anterior reinicia la
                                            ///< confirmación)
    void cancelInsert();                    ///< WS-048 (b): descarta la confirmación pendiente
    void stepBrowseChannel(int delta);      ///< modo explorar: canal destino anterior / siguiente
    void startScan(bool rescanAll);
    void cancelScan();
    void retryRow(int row); ///< pestaña Fallaron: quita de la lista negra y vuelve a escanear
    void scrollListTo(int row);
    void setFiltersOpen(bool open); ///< WS-078: despliega o pliega el panel de filtros dentro del cajón

    // WS-078: arrastre desde la biblioteca. La descripción es la que entienden CardZone y ChannelColumn.
    [[nodiscard]] juce::var dragDescriptionFor(int row) const;
    void beginDragRow(int row, const juce::MouseEvent& e);
    void endDrag(); ///< RackView lo llama al terminar cualquier arrastre

    // Consulta (pruebas y capturas)
    const LibraryFilter& filter() const noexcept
    {
        return filter_;
    }
    Tab tab() const noexcept
    {
        return tab_;
    }
    int rowCount() const noexcept;
    int rowHeight() const;
    int starHitWidth() const;
    int selectedRow() const noexcept
    {
        return selectedRow_;
    }
    const PluginDescription* rowPlugin(int row) const;
    const PluginDescription* selectedPlugin() const;
    const BlacklistEntry* rowFailure(int row) const;
    int totalPlugins() const noexcept;
    int failedCount() const noexcept
    {
        return static_cast<int>(blacklist_.size());
    }
    bool showLocked() const noexcept
    {
        return showMode_;
    }
    ChannelId browseChannel() const noexcept
    {
        return browseChannel_;
    }
    /// WS-048 (b): ¿espera confirmación porque insertar el plugin superaría el presupuesto de latencia?
    bool confirmingInsert() const noexcept
    {
        return confirming_;
    }
    /// WS-048 (b): cálculo vigente del plugin seleccionado en el canal destino (known = false sin selección).
    const InsertLatencyCheck& insertCheck() const noexcept
    {
        return check_;
    }
    WsButton& cancelInsertButton() noexcept
    {
        return cancelInsert_;
    }
    /// Texto que se muestra cuando la lista está vacía (vacío si hay filas).
    juce::String emptyMessage() const;
    /// Chips del panel de filtros (todos, en el orden en que se crearon).
    int chipCount() const noexcept
    {
        return static_cast<int>(chips_.size());
    }
    WsButton* chip(int index);
    /// Primer chip del panel con ese texto (nullptr si no existe).
    WsButton* chipByText(const juce::String& text);
    /// WS-078: chips de la fila compacta (los que caben) y el botón «Filtros (n)».
    int compactChipCount() const noexcept
    {
        return static_cast<int>(rowChips_.size());
    }
    WsButton* compactChip(int index);
    int compactChipsVisible() const;
    WsButton& filtersButton() noexcept
    {
        return filtersButton_;
    }
    bool filtersOpen() const noexcept
    {
        return filtersOpen_;
    }
    WsButton& closeButton() noexcept
    {
        return close_;
    }
    WsButton& clearSearchButton() noexcept
    {
        return clearSearch_;
    }
    WsButton& pluginsTabButton() noexcept
    {
        return tabPlugins_;
    }
    WsButton& failedTabButton() noexcept
    {
        return tabFailed_;
    }
    WsButton& chooseButton() noexcept
    {
        return choose_;
    }
    /// WS-113: «Añadir y seguir» (modo elegir al añadir): encadena varios plugins sin salir del cajón.
    WsButton& chooseStayButton() noexcept
    {
        return chooseStay_;
    }
    WsButton& scanButton() noexcept
    {
        return scan_;
    }
    WsButton& scanAllButton() noexcept
    {
        return scanAll_;
    }
    WsButton& cancelButton() noexcept
    {
        return cancel_;
    }
    WsButton& foldersButton() noexcept ///< WS-087: "Carpetas…" del pie
    {
        return folders_;
    }
    WsButton& clearFiltersButton() noexcept
    {
        return clearFilters_;
    }
    juce::TextEditor& searchEditor() noexcept
    {
        return search_;
    }
    /// WS-078: botones «Añadir a: n · Nombre» de la vista previa (modo explorar) y sus canales.
    int addToButtonCount() const noexcept
    {
        return static_cast<int>(targetButtons_.size());
    }
    WsButton* addToButton(int index);
    /// WS-078: tarjeta realizada de la fila (sólo las visibles tienen componente); nullptr si no.
    LibraryCard* cardAt(int row);
    int realizedCardCount() const noexcept
    {
        return static_cast<int>(cards_.size());
    }
    /// WS-078: geometría de la lista (coordenadas del contenido) y de la vista previa; vacío sin selección.
    juce::Rectangle<int> rowBounds(int row) const;
    juce::Rectangle<int> previewBounds() const noexcept
    {
        return previewArea_;
    }
    /// WS-093: dónde se pinta la miniatura grande de la vista previa (vacío = sin miniatura).
    juce::Rectangle<int> previewThumbnailBounds() const noexcept
    {
        return previewThumbArea_;
    }
    juce::Component& listContent() noexcept
    {
        return content_;
    }
    juce::Viewport& listViewport() noexcept
    {
        return listViewport_;
    }
    juce::Rectangle<int> footerBounds() const noexcept
    {
        return scanArea_;
    }
    /// WS-078: parámetros clave de la vista previa vigente.
    const KeyChips& previewKeys() const noexcept
    {
        return keyChips_;
    }
    ThumbnailCache& thumbnails() noexcept
    {
        return thumbs_;
    }
    int draggedRow() const noexcept
    {
        return draggedRow_;
    }

    std::function<void(CommandResult, const juce::String&)> onResult; ///< resultado + texto si fue Ok
    std::function<void(const juce::String&, NoticeClass)> onStatus;
    std::function<void()> onClose;  ///< cerrar el cajón (volver al Rack)
    std::function<void()> onPicked; ///< modo elegir: el plugin se cargó, vuelve al Rack
    /// WS-087: "Carpetas…" del pie; la app abre Ajustes › Plugins.
    std::function<void()> onFoldersRequested;
    /// WS-083: «Gestionar…» del menú de colecciones; la app abre Ajustes › Plugins.
    std::function<void()> onCollectionsRequested;
    /// WS-083: «Aplicar a: n · Canal» en una tarjeta de plantilla; RackView hace las comprobaciones y la aplica.
    std::function<void(const std::string& templateName, ChannelId channel)> onApplyTemplate;

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    void styleChanged() override;

private:
    enum class ChipKind
    {
        Format,
        Vendor,
        Category,
        Favorites,
        Recent,
        MaxLatency, ///< WS-048 (b): value = "1" | "3" | "10" | "" (cualquiera)
        Sort        ///< WS-048 (b): value = "name" | "latency"
    };
    struct Chip
    {
        std::unique_ptr<WsButton> button;
        ChipKind kind = ChipKind::Format;
        PluginFormatId format = PluginFormatId::Vst3;
        std::string value;
    };
    struct Caption
    {
        juce::Rectangle<int> area;
        juce::String text;
    };
    struct TextBlock
    {
        juce::Rectangle<int> area;
        juce::String text;
        int colour = 0; ///< 0 primario, 1 secundario, 2 aviso
        bool strong = false;
    };

    class FilterContent : public juce::Component
    {
    public:
        explicit FilterContent(const PluginLibraryView& owner) : owner_(owner)
        {
        }
        void paint(juce::Graphics& g) override
        {
            owner_.paintCaptions(g);
        }

    private:
        const PluginLibraryView& owner_;
    };
    /// Contenido desplazable de la lista: las tarjetas, la vista previa y, en «Fallaron», las filas de la lista negra.
    class ListContent : public juce::Component
    {
    public:
        explicit ListContent(PluginLibraryView& owner) : owner_(owner)
        {
        }
        void paint(juce::Graphics& g) override
        {
            owner_.paintList(g);
        }
        void mouseUp(const juce::MouseEvent& e) override
        {
            owner_.listClicked(e.getPosition());
        }

    private:
        PluginLibraryView& owner_;
    };
    class ListViewport : public juce::Viewport
    {
    public:
        std::function<void()> onScrolled;
        void visibleAreaChanged(const juce::Rectangle<int>& area) override
        {
            juce::Viewport::visibleAreaChanged(area);
            if (onScrolled)
                onScrolled();
        }
    };

    void rebuildChips();
    void layoutFilterPanel(int width);
    int layoutFilters(int width);
    void layoutCompactRow(juce::Rectangle<int> row);
    void syncChips();
    void rebuildRows();
    void rebuildTargetButtons();
    void updateButtons();
    void say(const juce::String& text, NoticeClass cls);
    void report(CommandResult result, const juce::String& okText = {});
    void applyFilterChange();
    void cancelConfirm();
    void refreshInsertCheck();
    void refreshKeyChips();
    void layoutList();
    int layoutPreview(int top, int width);
    void syncCards();
    void updateCardModel(int row, LibraryCard& card);
    /// Pide la imagen de catálogo con ese ancho si no se pidió ya (por tipo: revisión y ancho igual o mayor).
    void requestThumbnail(const PluginDescription& plugin, int width);
    juce::Image thumbnailFor(const PluginDescription& plugin);
    void paintCaptions(juce::Graphics& g) const;
    void paintList(juce::Graphics& g) const;
    void paintPreview(juce::Graphics& g) const;
    void paintFailedRow(juce::Graphics& g, int row, juce::Rectangle<int> area) const;
    void paintTemplateRows(juce::Graphics& g) const;
    void paintMissingRows(juce::Graphics& g) const;
    void collectionsChanged();
    void paintScanBar(juce::Graphics& g) const;
    /// Título y pista del aviso de lista vacía (dos frases completas, cada una con su clave); vacío si hay filas.
    struct EmptyText
    {
        juce::String title;
        juce::String hint;
    };
    EmptyText emptyText() const;
    void paintEmpty(juce::Graphics& g) const;
    void listClicked(juce::Point<int> position);
    int chainLength(ChannelId channel) const;
    int retryHitWidth() const;
    int failedRowHeight() const;
    int cardGap() const;
    juce::String channelLabel(ChannelId channel) const;
    juce::String targetText() const;
    void addChip(std::vector<Chip>& into, juce::Component& parent, ChipKind kind, const juce::String& text,
                 PluginFormatId format, std::string value);

    IRackSource& rack_;
    IPluginLibrarySource& library_;
    LibraryPrefs& prefs_;

    // Datos leídos
    bool showMode_ = false;
    bool limitReached_ = false;
    std::vector<ChannelId> channelIds_;
    std::vector<AddTarget> targets_;
    ScannerState scanner_;
    std::vector<BlacklistEntry> blacklist_;
    std::size_t catalogSignature_ = 0;
    std::size_t catalogSize_ = 0;

    // Estado de la vista
    LibraryFilter filter_;
    Tab tab_ = Tab::Plugins;
    std::optional<PickTarget> pick_;
    // WS-203: «Añadir y seguir» con colocación: plugins del canal antes de añadir y si falta resolver el ancla del
    // siguiente
    std::vector<PluginId> stayBefore_;
    bool stayResolve_ = false;
    std::vector<PluginId> pluginIdsOf(ChannelId channel) const;
    void resolveStayAnchor(ChannelId channel);
    ChannelId browseChannel_;
    std::vector<std::size_t> rows_; ///< índices del catálogo que pasan el filtro
    std::optional<PluginKey> selectedKey_;
    int selectedRow_ = -1;
    bool updating_ = false;
    bool firstRefresh_ = true;
    bool filtersOpen_ = false;
    bool showThumbnails_ = true;
    int draggedRow_ = -1;
    float budgetMs_ = 0.0f;    ///< WS-048 (b): `RackState::latencyBudgetMs`
    bool confirming_ = false;  ///< WS-048 (b): el siguiente "Añadir" confirma pasarse del presupuesto
    InsertLatencyCheck check_; ///< WS-048 (b)
    KeyChips keyChips_;        ///< WS-078: parámetros clave de la vista previa

    // Miniaturas de catálogo (WS-078): qué se pidió ya («FORMATO:uid» -> revisión y ancho) y la caché de imágenes.
    ThumbnailCache thumbs_;
    std::unordered_map<std::string, std::pair<std::uint64_t, int>> thumbRequested_;

    // Componentes
    WsButton close_{juce::String::fromUTF8("\xc3\x97")};
    TextField search_;
    WsButton clearSearch_{juce::String::fromUTF8("\xc3\x97")};
    juce::Viewport filterViewport_;
    FilterContent filterContent_{*this};
    std::vector<Chip> chips_;    ///< panel de filtros desplegado
    std::vector<Chip> rowChips_; ///< fila compacta (subconjunto de los chips, con los mismos efectos)
    WsButton filtersButton_{tr("app.library.filters.label")};
    std::vector<Caption> captions_;
    WsButton clearFilters_{tr("app.library.clearFilters")};
    WsButton tabPlugins_{tr("app.library.tab.plugins", {{"total", 0}})};
    WsButton tabFailed_{tr("app.library.tab.failed", {{"n", 0}})};
    WsButton tabTemplates_{tr("app.library.tab.templates", {{"n", 0}})}; ///< WS-083
    WsButton collectionButton_{tr("app.library.collection.menuButton")}; ///< WS-083
    WsButton previewCollection_{tr("app.library.preview.collection")};   ///< WS-083
    ListViewport listViewport_;
    ListContent content_;
    std::map<int, std::unique_ptr<LibraryCard>> cards_; ///< sólo las filas visibles (más una de margen)
    std::vector<std::unique_ptr<WsButton>> targetButtons_;
    WsButton choose_{tr("app.library.choose.choose")};
    WsButton chooseStay_{tr("app.library.button.chooseStay")};     ///< WS-113
    WsButton cancelInsert_{tr("app.library.button.cancelInsert")}; ///< WS-048 (b): sólo visible mientras se confirma
    WsButton scan_{tr("app.library.button.scan")};
    WsButton scanAll_{tr("app.library.button.scanAll")};
    WsButton cancel_{tr("app.library.button.cancelScan")};
    WsButton folders_{tr("app.library.button.folders")}; ///< WS-087

    // Geometría calculada en resized() y layoutList()
    juce::Rectangle<int> headerTitleArea_, filterRowArea_, scanArea_, progressArea_, scanTextArea_, previewArea_;
    std::vector<int> rowTops_; ///< y de cada fila en el contenido (+ un último valor = alto total)
    std::vector<TextBlock> previewBlocks_;
    std::vector<Caption> previewPills_;                           ///< chips de parámetros clave de la vista previa
    juce::Rectangle<int> previewThumbArea_;                       ///< WS-093: miniatura grande de la vista previa
    juce::Image previewThumb_;                                    ///< WS-093: nula = sin miniatura
    std::shared_ptr<const ThumbnailPayload> previewThumbPayload_; ///< WS-093: la que se usó en el último layout
    bool layingOutList_ = false; ///< WS-093: pedir la miniatura de la vista previa puede avisar y volver a entrar
    bool syncingCards_ = false;  ///< pedir una miniatura puede avisar al oyente y volver a entrar
    juce::Rectangle<int> targetCaptionArea_;
    int previewHeight_ = 0;
    int compactVisible_ = 0;

    // ---- WS-083
    struct TemplateRow
    {
        TemplateInfo info;
        juce::Rectangle<int> area; ///< en coordenadas del contenido
        std::vector<TextBlock> blocks;
        juce::Rectangle<int> captionArea;
        std::vector<std::unique_ptr<WsButton>> apply;
        std::vector<ChannelId> channels; ///< canal de cada botón de `apply`
    };
    void rebuildTemplateRows();
    void layoutTemplateRows(int viewW, int& y);
    void layoutMissingRows(int viewW, int& y);
    void showPanel(const juce::String& title, std::vector<ChoiceEntry> entries, const juce::String& message = {});
    void openNewCollectionEntry(const std::optional<PluginKey>& addPlugin, const std::string& pluginName);
    juce::String collectionButtonText() const;
    TemplateStore* templates_ = nullptr;
    std::string collectionsSignature_;
    std::vector<TemplateRow> templateRows_;
    std::vector<CollectionItem> missingItems_;
    std::vector<juce::Rectangle<int>> missingRowAreas_; ///< en coordenadas del contenido
    juce::Rectangle<int> missingCaptionArea_;
    std::unique_ptr<ChainChoicePanel> panel_;
    enum class PanelKind
    {
        None,
        FilterMenu,
        PluginPicker
    };
    PanelKind panelKind_ = PanelKind::None;
    TextEntryPanel entry_;
};
} // namespace backlinedsp::ui
