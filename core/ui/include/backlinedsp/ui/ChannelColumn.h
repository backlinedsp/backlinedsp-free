#pragma once

#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/CardZone.h"
#include "backlinedsp/ui/ChainStrip.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/MeterHold.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/RackGrid.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
/// WS-081: lo que la vista previa del recall marca en una columna (puntos ámbar). Solo pinta; no recibe toques ni
/// cambia nada del canal.
struct ColumnPreview
{
    bool header = false; ///< el canal tiene algún cambio
    bool trim = false;
    bool mute = false;
    bool sends = false;
    std::vector<PluginId> slots;

    [[nodiscard]] bool any() const noexcept
    {
        return header || trim || mute || sends || !slots.empty();
    }
    friend bool operator==(const ColumnPreview&, const ColumnPreview&) = default;
};

/// Botón M / S / B de la tira v2 (WS-075): `ctl` de alto, la letra en `bodyStrong` y, encendido, el relleno y la tinta
/// de su estado (M `dangerFill` + `onDanger`, S `accent` + `onAccent`, B `bypass` + `onBypass`). Apagado lleva borde
/// `line`; el estado nunca depende sólo del color (la letra pasa a SemiBold y el borde engorda). Un toque conmuta.
/// WS-225 (a2): el NOMBRE del canal es el botón de edición (sustituye al botón de acceso rápido): cubre toda el área
/// del título de la cabecera (primera y segunda línea, alto de la cabecera). Un toque abre la pantalla de plugin del
/// canal (el último plugin tocado; sin plugins, la biblioteca) por el mismo camino de siempre. El texto y la flecha «›»
/// los pinta la tira; aquí sólo el toque, el nombre accesible («Abrir <nombre>»), el foco de teclado y un tinte
/// mientras se pulsa.
class StripNameButton : public DesignComponent
{
public:
    StripNameButton();
    /// Lo que hace un toque (los tests y el teclado lo usan sin entrada simulada).
    void activate();
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    std::function<void()> onClick;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    bool pressed_ = false;
};

class StripToggle : public DesignComponent
{
public:
    enum class Kind
    {
        Mute,
        Solo,
        Bypass
    };
    StripToggle(Kind kind, juce::String letter, juce::String accessibleName);

    void setActive(bool active);
    [[nodiscard]] bool isActive() const noexcept
    {
        return active_;
    }
    /// Lo que hace un toque (los tests y `runAction` lo usan sin entrada simulada).
    void toggle();
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

    std::function<void(bool)> onToggle;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    Kind kind_;
    juce::String letter_;
    bool active_ = false;
};

/// Zona «Añadir plugin»: alto compacto, borde de trazos `lineStrong` y rótulo `caption` `fg2`. Un toque pide
/// añadir un plugin a ese canal.
class AddZone : public DesignComponent
{
public:
    AddZone();
    void setText(const juce::String& text);
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    [[nodiscard]] bool contentFits() const override;
    /// Lo que hace un toque.
    void activate();

    std::function<void()> onClick;

    void paint(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    juce::String text_;
};

/// WS-205: una celda táctil del pie de la tira: un rótulo `caption` en una línea con borde `lineStrong` y alto
/// compacto. La ruta («→ Sal 1-2», abre «Va a») y los envíos («↗ Reverb −12», abren la Cadena). El texto ya viene
/// recortado a lo que cabe (`stripRoute`); si aun así se pasa, se corta con «…». `warn`: lo pinta con el color de error
/// (una salida que el dispositivo no tiene); el texto dice lo mismo, el color no es la única señal.
class StripFooterCell : public DesignComponent
{
public:
    StripFooterCell();
    void setText(const juce::String& text, bool warn = false);
    [[nodiscard]] const juce::String& text() const noexcept
    {
        return text_;
    }
    [[nodiscard]] bool warn() const noexcept
    {
        return warn_;
    }
    /// Ancho que pide el texto entero (borde y relleno incluidos).
    [[nodiscard]] int idealWidth() const;
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    [[nodiscard]] bool contentFits() const override;
    /// Lo que hace un toque.
    void activate();

    std::function<void()> onClick;

    void paint(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    juce::String text_;
    bool warn_ = false;
};

/// Tira de un canal del Rack v2 (WS-075): barra de color, cabecera (insignia con el
/// número, nombre, origen, botón de grafo y «⋯»), zona de tarjetas (`CardZone`, WS-073), zona «Añadir» si sobra sitio,
/// pie con la ruta de salida y, si manda a buses, la fila de envíos (WS-205), medidores IN/OUT, fader del trim con su
/// valor y M / S / B. Se actualiza por partes: un cambio de parámetro sólo repinta el componente afectado y los
/// medidores sólo su pozo. No toca el motor: habla con la fuente por los mismos comandos de siempre (a través de
/// `RackView`). @thread main
class ChannelColumn : public DesignComponent, public juce::DragAndDropTarget
{
public:
    explicit ChannelColumn(IRackSource& source);
    ~ChannelColumn() override = default;

    void setView(const ChannelView& view, int position, bool showMode,
                 std::vector<std::pair<ChannelId, juce::String>> targets);
    /// WS-196: canales físicos de entrada y salida del dispositivo (-1 = no se sabe). Con ellos la cabecera rotula una
    /// entrada o salida que el dispositivo no tiene («Ent 3 · no disponible»). Sólo repinta la cabecera si cambian.
    void setDevicePorts(int inputs, int outputs);
    void setMeters(const ChannelMeters& meters);
    /// Aviso de la fuente: lo reenvía a la zona de tarjetas (reconstruye sólo si toca a este canal).
    void handleChange(const RackChange& change);
    /// `Hc` efectivo de la fila (`RackGrid::clientHeight`). Sin él (0) se deduce del alto propio.
    void setWindowContext(int clientHeight);
    void setPrefs(const LibraryPrefs* library, UiPrefs* ui);
    /// WS-113: ventanas flotantes abiertas, para el indicador de las tarjetas.
    void setFloating(const FloatingSet* floating);
    void setShowThumbnails(bool show);

    // ---- WS-143: reparto por fila. Fader y medidores de todas las tiras de una fila empiezan a la misma altura y
    // miden lo mismo; lo marca la tira con más contenido arriba. `RackView` reúne los `contentHeight()` de la fila y
    // devuelve la zona común con `setRowListZone` (0 = la propia). `onContentChanged` avisa cuando cambia el contenido
    // propio.
    [[nodiscard]] int contentHeight() const noexcept
    {
        return contentH_;
    }
    [[nodiscard]] int zoneBudget() const noexcept
    {
        return zoneBudget_;
    }
    [[nodiscard]] int faderBase() const noexcept
    {
        return faderBase_;
    }
    void setRowListZone(int zone);
    std::function<void()> onContentChanged;

    ChannelId channelId() const noexcept
    {
        return view_.id;
    }
    bool containsPlugin(PluginId plugin) const;
    /// Rectángulo de la tarjeta del plugin en coordenadas de la columna (vacío si no se ve: no está aquí o está en
    /// «+N»).
    juce::Rectangle<int> slotBounds(PluginId plugin) const;
    std::unique_ptr<SlotMenuPreview> makeMenuPreview(PluginId plugin, int width) const;

    /// Ancho mínimo de una tira con la densidad dada (`stripMinWidth`).
    static int minWidth(Density d);
    /// Alto mínimo de una tira con `slotCount` tarjetas llenas, fader mínimo, el pie de la ruta de salida y, con
    /// `sendCount` > 0, la fila de envíos (WS-205).
    static int requiredHeight(Density d, int slotCount, int sendCount = 0);
    int requiredHeight() const;

    // ---- Partes (los tests y la galería las usan) ----
    IconButton& graphIcon() noexcept
    {
        return graph_;
    }
    IconButton& menuButton() noexcept
    {
        return menu_;
    }
    /// WS-225 (a2): el nombre del canal, botón de edición (abre la pantalla de plugin). Cubre `titleBounds()`.
    StripNameButton& nameButton() noexcept
    {
        return name_;
    }
    /// WS-225 (a2): ancho de la flecha «›» que cierra el nombre (reservado a la derecha del texto).
    [[nodiscard]] int nameArrowWidth() const;
    /// WS-225 (a2): tamaño de letra del nombre en la cabecera: el normal si cabe; si no, se reduce paso a paso hasta 13
    /// px y sólo entonces se corta con «…» (`truncated`). La segunda línea no cambia de tamaño.
    [[nodiscard]] NameFit nameFit() const;
    /// El nombre del canal en la fuente de la cabecera a otro tamaño (en px de em).
    [[nodiscard]] juce::Font nameFontAt(float emPx) const;
    CardZone& cards() noexcept
    {
        return zone_;
    }
    BigMeter& inMeter() noexcept
    {
        return inMeter_;
    }
    BigMeter& outMeter() noexcept
    {
        return outMeter_;
    }
    BigFader& fader() noexcept
    {
        return fader_;
    }
    StripToggle& muteToggle() noexcept
    {
        return mute_;
    }
    StripToggle& soloToggle() noexcept
    {
        return solo_;
    }
    StripToggle& bypassToggle() noexcept
    {
        return bypass_;
    }
    AddZone& addZone() noexcept
    {
        return add_;
    }
    /// WS-205: el pie de la tira. Envíos a buses (sólo visible si el canal los tiene) y ruta de salida.
    StripFooterCell& sendsRow() noexcept
    {
        return sends_;
    }
    StripFooterCell& routeRow() noexcept
    {
        return route_;
    }
    /// WS-219 (c, 6A): el texto con el que la segunda línea de la cabecera avisa de la escucha: «ESCUCHANDO ENTRADA»,
    /// si no cabe «ESCUCHANDO»; vacío si no está en escucha o ni así cabe (entonces la línea conserva su texto normal).
    juce::String listenCaptionText() const;
    /// Zona del nombre y la entrada en la cabecera (WS-180 c); los tests comparan su ancho con la línea base.
    juce::Rectangle<int> titleBounds() const noexcept
    {
        return titleArea_;
    }
    const ChannelView& view() const noexcept
    {
        return view_;
    }

    /// WS-209 (a): lo mismo que un toque en «Añadir plugin» (con SHOW o sin sitio explica el motivo, sin abrir nada).
    void requestAddPlugin()
    {
        add_.activate();
    }
    /// Abre el menú del slot (el mismo de siempre más «Fijar en la tira»).
    void showSlotMenu(PluginId plugin, juce::Component* target);

    std::function<void(PluginId, SlotChoice)> onChoice;
    std::function<void(PluginId)> onOpenScreen;             ///< tarjeta: pantalla de plugin
    std::function<void(PluginId)> onEye;                    ///< WS-155: ojo de la tarjeta (ventana flotante)
    std::function<void(ChannelId)> onAddRequested;          ///< zona «Añadir plugin»
    std::function<void(ChannelId)> onOpenChain;             ///< icono de grafo, fila de envíos
    std::function<void(ChannelId)> onRouteRequested;        ///< WS-205: la ruta del pie abre «Va a»
    std::function<void(ChannelId, PluginId)> onOpenChainAt; ///< «+N más»
    std::function<void(ChannelId)> onMenu;                  ///< botón «⋯» de la cabecera (WS-090)
    std::function<void(ChannelId)> onOpenPanel; ///< WS-209 (a), WS-225 (a2): el nombre abre la pantalla de plugin
    std::function<void(PluginId)>
        onTouched; ///< WS-209 (a): se abrió el mini-panel de un plugin o se movió un parámetro
    std::function<void(ChannelId, bool)> onMute, onSolo, onChainBypass;
    std::function<void(ChannelId, float)> onTrim;
    std::function<void(CommandResult)> onResult; ///< rechazos del motor desde las tarjetas
    std::function<void(const std::string&, NoticeClass)> onStatus;

    // ---- WS-076: arrastrar y soltar (la zona de tarjetas decide; la columna lo reenvía) ----
    std::function<void(const CardZone::DropRequest&)> onDrop;
    std::function<void(const std::string&)> onDropRejected;
    std::function<void(const std::string&, bool)> onDropHint;
    std::function<void(PluginId, MoveDir)> onKeyMove;
    std::function<std::string()> undoText; ///< «Deshacer: mover «X»»; vacío = nada que deshacer (menú del slot)
    std::function<void()> onUndo;
    // juce::DragAndDropTarget: soltar fuera de las tarjetas pero dentro de la tira = al final de la cadena
    bool isInterestedInDragSource(const SourceDetails&) override;
    void itemDragEnter(const SourceDetails&) override;
    void itemDragMove(const SourceDetails&) override;
    void itemDragExit(const SourceDetails&) override;
    void itemDropped(const SourceDetails&) override;

    /// WS-081: marca (o desmarca con una vista vacía) lo que cambiaría con el snapshot que se está previsualizando.
    void setPreview(const ColumnPreview& preview);
    const ColumnPreview& preview() const noexcept
    {
        return preview_;
    }

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    void layoutParts();
    /// WS-205: reparte los textos del pie según el ancho de la tira; sólo recompone si cambió algo.
    void refreshFooterText();
    void placeFooter();
    [[nodiscard]] int windowContext() const;
    [[nodiscard]] bool locked() const;

    IRackSource& source_;
    ColumnPreview preview_;
    ChannelView view_;
    int position_ = 0;
    int deviceInputs_ = -1;  ///< WS-196
    int deviceOutputs_ = -1; ///< WS-196
    bool showMode_ = false;
    int clientHeight_ = 0;
    std::vector<std::pair<ChannelId, juce::String>> targets_;

    CardZone zone_;
    IconButton graph_, menu_;
    StripNameButton name_;
    BigMeter inMeter_, outMeter_;
    BigFader fader_;
    StripToggle mute_{StripToggle::Kind::Mute, tr("app.rack.mark.mute"), tr("app.rack.strip.mute")};
    StripToggle solo_{StripToggle::Kind::Solo, tr("app.rack.mark.solo"), tr("app.rack.strip.solo")};
    StripToggle bypass_{StripToggle::Kind::Bypass, tr("app.rack.mark.bypass"), tr("app.rack.strip.bypass")};
    StripFooterCell route_, sends_; ///< WS-205
    AddZone add_;
    MeterHold inHold_, outHold_;

    UiPrefs* uiPrefs_ = nullptr;
    std::array<int, 3> zoneKey_{}; ///< (Hc, ancho) con los que se configuró la zona de tarjetas por última vez
    int zoneTop_ = 0;
    int zoneHeight_ = 0;
    int contentH_ = 0;                           ///< alto que pide la lista propia (tarjetas, «Añadir» y pie)
    int routeW_ = 0, sendsW_ = 0, footerY_ = -1; ///< WS-205: reparto del pie en una fila
    std::string footerKey_;                      ///< WS-205: lo que determinó el último texto del pie
    int zoneBudget_ = 0;                         ///< `Z`
    int faderBase_ = 0;                          ///< `F`
    int rowZone_ = 0;                            ///< zona de lista común de la fila (0 = ninguna)
    int headerH_ = 0;                            ///< alto de la cabecera (WS-180 c): `channelBar + ctl + stripPad`
    juce::Rectangle<int> badge_;                 ///< bloque inverso del número (WS-180 c)
    juce::Rectangle<int> titleArea_;
};
} // namespace backlinedsp::ui
