#pragma once

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/MiniPanelView.h"
#include "backlinedsp/ui/MoreCard.h"
#include "backlinedsp/ui/PluginCardView.h"
#include "backlinedsp/ui/ThumbnailCache.h"
#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/DragLogic.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/LibraryDrawerLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/StripLayout.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace backlinedsp::ui
{
/// Zona de tarjetas de una tira del Rack v2 (WS-073): las tarjetas de plugin de un
/// canal con datos reales, el mini-panel desplegado bajo la tarjeta abierta y la tarjeta «+N más». Pide la disposición
/// a `layoutStrip` (lógica pura), no hace scroll y no cambia la disposición por un cambio de estado de un plugin.
///
/// El anfitrión (la tira de WS-075, la galería o un test) la dimensiona con `setWindowContext(Hc, cardWidth)`:
/// `zoneSize()` da el tamaño que le corresponde (ancho de tarjeta × `Z`). Reenvía a `handleChange` los avisos de la
/// fuente (la fuente sólo admite un oyente, que es de la vista). @thread main
///
/// Gestos: un toque en la tarjeta despliega o pliega su mini-panel (uno por tira); si no hay panel (perfil con menos de
/// 2 parámetros clave o no cabe) abre la pantalla de plugin. Doble toque en la tarjeta o «Abrir todo ›» abren la
/// pantalla de plugin; «⋯» o pulsación larga abren el menú; Esc pliega el panel. «+N más» abre la vista Cadena del
/// canal con el foco en el primer oculto, o, con SHOW, la pantalla de plugin del primer oculto.
///
/// Arrastrar y soltar (WS-076): cada tarjeta es origen de arrastre (ratón: 8 px; dedo: 300 ms de pulsación) y la zona
/// es destino. Entre tarjetas sale una línea de inserción de 3 px `accent` («Mover aquí» o «Copiar aquí» con
/// Ctrl/Alt/Cmd); encima de una tarjeta, borde `accent`, fondo `accentTint` y «Reemplazar». Lo no permitido (SHOW,
/// límite de la edición, canal con routing libre) se marca con `danger`. La zona no envía nada: decide y avisa por
/// `onDrop`.
class CardZone : public DesignComponent, public juce::DragAndDropTarget, private juce::Timer
{
public:
    explicit CardZone(IRackSource& source);
    ~CardZone() override;

    void setChannel(ChannelId channel);
    [[nodiscard]] ChannelId channel() const noexcept
    {
        return channel_;
    }
    /// `Hc` (alto de cliente de la ventana) y ancho de la tira. Con ellos sale `Z`, el ancho de tarjeta y el reparto.
    void setWindowContext(int clientHeight, int cardWidth);
    /// WS-205: alto que la tira reserva al pie (ruta y envíos): sale del presupuesto de las tarjetas. 0 = ninguno.
    void setFooterReserve(int reserve);
    [[nodiscard]] juce::Point<int> zoneSize() const;
    /// Perfil de parámetros clave (`plugin-library.json`) y preferencias de UI (fijados). Opcionales y no se poseen.
    void setPrefs(const LibraryPrefs* library, UiPrefs* ui);
    /// WS-113: ventanas flotantes abiertas (para el indicador de la tarjeta). No se posee; nullptr = ninguna.
    void setFloating(const FloatingSet* floating);
    /// Preferencia «Miniaturas de los plugins». WS-210: el módulo del Rack lleva el dibujo de trazo y no pide ni
    /// decodifica imágenes (las miniaturas se ven en la biblioteca, la pantalla de plugin y la Cadena).
    void setShowThumbnails(bool show);
    [[nodiscard]] bool showThumbnails() const noexcept
    {
        return showThumbnails_;
    }

    /// Reconstruye con el estado actual de la fuente.
    void refresh();
    /// Aviso de la fuente: reconstruye si toca a este canal, actualiza el mini-panel si cambiaron sus parámetros y
    /// repinta la tarjeta cuyo miniatura llegó.
    void handleChange(const RackChange& change);

    /// Tarjeta abierta (con mini-panel) o nullopt.
    [[nodiscard]] std::optional<PluginId> openPlugin() const noexcept
    {
        return open_;
    }
    void setOpenPlugin(std::optional<PluginId> plugin);
    /// Pliega el panel; true si había uno abierto.
    bool closePanel();
    /// Un toque en la tarjeta de ese plugin (lo que haría el usuario).
    void activateCard(PluginId plugin);
    /// WS-075: fija o suelta el plugin en la tira (preferencia de UI por sesión). false si no hay preferencias, el
    /// plugin no está aquí o no cambió nada.
    bool setPinned(PluginId plugin, bool pinned);

    [[nodiscard]] const StripLayout& stripLayout() const noexcept
    {
        return layout_;
    }
    [[nodiscard]] const std::vector<SlotView>& slots() const noexcept
    {
        return slots_;
    }
    [[nodiscard]] PluginCardView* cardFor(PluginId plugin);
    [[nodiscard]] MiniPanelView* panel() noexcept
    {
        return panelVisible_ ? panel_.get() : nullptr;
    }
    [[nodiscard]] MoreCard* moreCard() noexcept
    {
        return moreVisible_ ? &more_ : nullptr;
    }
    [[nodiscard]] ThumbnailCache& thumbnails() noexcept
    {
        return cache_;
    }
    [[nodiscard]] const ThumbnailRequests& thumbnailRequests() const noexcept
    {
        return requests_;
    }
    // ---- WS-076: arrastrar y soltar ----
    /// Lo que pide un arrastre ya decidido y válido; quien lo recibe lo ejecuta y lo deja en la pila de deshacer.
    struct DropRequest
    {
        DropAction action = DropAction::None;
        PluginId plugin;       ///< el arrastrado
        ChannelId from;        ///< canal de origen
        int fromIndex = 0;     ///< posición de origen
        ChannelId to;          ///< este canal
        int gap = 0;           ///< hueco de destino (mover y copiar)
        PluginId targetPlugin; ///< reemplazar: el que se sustituye
        bool askKind = false;  ///< Táctil entre tiras: preguntar «Mover» o «Copiar» antes de ejecutar
        std::string confirmText;
        bool fromLibrary =
            false; ///< WS-078: el origen es la biblioteca (`action` = Add o Replace; `libraryRef` es el plugin)
        PluginRef libraryRef;
    };
    [[nodiscard]] static juce::var dragDescription(PluginId plugin, ChannelId from);
    [[nodiscard]] static bool parseDragDescription(const juce::var& description, PluginId& plugin, ChannelId& from);
    /// WS-078: lo que arrastra una tarjeta de la biblioteca: objeto `{kind:"library", format, uid, name, vendor,
    /// latency}`. No lleva ningún plugin del rack: la tira decide con los datos que viajan en la descripción.
    [[nodiscard]] static juce::var libraryDragDescription(const PluginDescription& plugin);
    [[nodiscard]] static bool parseLibraryDescription(const juce::var& description, LibraryDragInfo& out);
    /// ¿La descripción es de un arrastre que esta zona entiende (tarjeta del rack o de la biblioteca)?
    [[nodiscard]] static bool isAcceptedDrag(const juce::var& description);
    /// WS-078: decisión para soltar una tarjeta de la biblioteca en `target` (cupo, SHOW, presupuesto, routing libre).
    [[nodiscard]] DropDecision evaluateLibraryDrop(const LibraryDragInfo& info, DropTarget target) const;
    /// Dónde cae una posición vertical de la zona.
    [[nodiscard]] DropTarget targetForY(int y) const;
    /// Decisión para soltar `plugin` en `target` de esta zona (con el modificador actual).
    [[nodiscard]] DropDecision evaluateDrop(PluginId plugin, DropTarget target) const;
    /// Arrastre pasando por encima: dibuja el destino y avisa por `onDropHint`. `y` en coordenadas de la zona.
    void dragOverY(const juce::var& description, int y);
    void dragExit();
    /// Suelta: decide, y si es válido avisa por `onDrop`; si no, por `onDropRejected` con el motivo.
    void dropAtY(const juce::var& description, int y);
    /// Destino pintado ahora (los tests lo miran).
    [[nodiscard]] DropTarget dropPreviewTarget() const noexcept
    {
        return preview_;
    }
    [[nodiscard]] const DropDecision& dropPreviewDecision() const noexcept
    {
        return previewDecision_;
    }
    /// La tarjeta de origen se enseña como hueco mientras dura el arrastre (la pone/quita la vista contenedora).
    void setDraggedPlugin(std::optional<PluginId> plugin);
    [[nodiscard]] std::optional<PluginId> draggedPlugin() const noexcept
    {
        return dragged_;
    }
    /// Sonda del modificador de copiar (Ctrl/Alt/Cmd); sin ella, el estado actual del teclado. Las pruebas la
    /// sustituyen.
    std::function<bool()> copyModifier;
    /// Tarjetas visibles con su rango vertical, en coordenadas de la zona.
    [[nodiscard]] std::vector<CardSpan> cardSpans() const;

    /// Los componentes que se ven, para la auditoría de la galería.
    [[nodiscard]] std::vector<DesignComponent*> visibleParts();

    // ---- Salidas ----
    std::function<void(PluginId)> onOpenScreen; ///< pantalla de plugin (doble toque, «Abrir todo», sin panel)
    std::function<void(PluginId)>
        onTouched;                       ///< WS-209 (a): se abrió el mini-panel de un plugin o se movió un parámetro
    std::function<void(PluginId)> onEye; ///< WS-155: ojo de la tarjeta (abrir o cerrar la ventana flotante del plugin)
    std::function<void(PluginId, juce::Component*)> onMenu; ///< menú del slot; sin él sale el menú básico de la tira
    std::function<void(ChannelId, PluginId)> onOpenChain;   ///< «+N más»: Vista Cadena con el foco en el primer oculto
    std::function<void(CommandResult)> onResult;            ///< rechazos del motor (p. ej. bypass)
    std::function<void()> onPinsChanged;                    ///< se fijó o soltó un plugin
    std::function<void()> onLayoutChanged;                  ///< WS-075: se reconstruyó la zona (cambió lo que ocupa)
    std::function<void(const DropRequest&)> onDrop;         ///< WS-076: soltar válido
    std::function<void(const std::string&)> onDropRejected; ///< WS-076: soltar no permitido (motivo en UTF-8)
    std::function<void(const std::string&, bool)> onDropHint; ///< WS-076: texto del destino y si es válido; vacío = fin
    std::function<void(PluginId, MoveDir)> onKeyMove;         ///< WS-076: Ctrl+flechas en una tarjeta

    bool keyPressed(const juce::KeyPress&) override;
    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;

    // juce::DragAndDropTarget
    bool isInterestedInDragSource(const SourceDetails&) override;
    void itemDragEnter(const SourceDetails&) override;
    void itemDragMove(const SourceDetails&) override;
    void itemDragExit(const SourceDetails&) override;
    void itemDropped(const SourceDetails&) override;

protected:
    void styleChanged() override;

private:
    void beginDrag(PluginId plugin, PluginCardView& card, const juce::MouseEvent& e);
    [[nodiscard]] bool copyModifierDown() const;
    [[nodiscard]] int gapLineY(int gap) const;
    void timerCallback() override;
    void rebuild();
    void layoutChildren();
    void showDefaultMenu(PluginId plugin, juce::Component* target);
    [[nodiscard]] const SlotView* slotOf(PluginId plugin) const;
    /// WS-155: ¿tiene editor propio? Se pregunta una vez por plugin (el detalle copia sus parámetros) y se recuerda.
    [[nodiscard]] EditorKnowledge editorKnowledge(const SlotView& slot);
    [[nodiscard]] int indexOf(PluginId plugin) const;
    [[nodiscard]] int cardWidth() const;
    [[nodiscard]] StripLayoutInput layoutInput(std::optional<int> openIndex) const;
    [[nodiscard]] static std::int64_t nowMs();

    IRackSource& source_;
    ChannelId channel_;
    int clientHeight_ = 0;
    int cardWidth_ = 0;
    int footerReserve_ = 0; ///< WS-205
    const LibraryPrefs* libraryPrefs_ = nullptr;
    UiPrefs* uiPrefs_ = nullptr;
    bool showThumbnails_ = true;
    const FloatingSet* floating_ = nullptr; ///< WS-113
    struct EditorCacheEntry                 ///< WS-155
    {
        std::string uid;
        bool hasEditor = true;
    };
    std::map<std::uint32_t, EditorCacheEntry> editorCache_;
    bool showMode_ = false;
    std::string sessionId_;
    std::vector<SlotView> slots_;
    std::optional<PluginId> open_;
    StripLayout layout_;
    ThumbnailCache cache_;
    ThumbnailRequests requests_;
    SanitizeTracker sanitize_;
    std::map<std::uint32_t, std::unique_ptr<PluginCardView>> cards_;
    std::unique_ptr<MiniPanelView> panel_;
    MoreCard more_;
    bool panelVisible_ = false;
    bool moreVisible_ = false;
    bool rebuilding_ = false;
    bool pendingRebuild_ = false;
    std::optional<PluginId> dragged_;
    DropTarget preview_;
    DropDecision previewDecision_;
};
} // namespace backlinedsp::ui
