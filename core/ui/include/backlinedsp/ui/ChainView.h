#pragma once

#include "backlinedsp/session/PluginPlacement.h"
#include "backlinedsp/ui/ChainOutputColumn.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/TextEntryPanel.h"
#include "backlinedsp/ui/ThumbnailCache.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChainNodeHelp.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/EyeLogic.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace backlinedsp::ui
{
// Lienzo: nodos en columnas y cables (cúbicas). Pinta y traduce los toques a un Hit; no conoce el motor.
class ChainCanvas : public WsComponent, public help::PointHelpProvider
{
public:
    ChainCanvas();

    void setState(const ChainState& state);
    void setZoom(double zoom);
    void setSelection(NodeId node, int edge);
    /// Salida elegida del borrador de conexión (NodeId{} = ninguno): se resaltan los destinos válidos.
    void setDraft(NodeId source);
    /// Modo SHOW: los comandos de routing se ven atenuados.
    void setLocked(bool locked);

    const ChainGeometry& geometry() const noexcept
    {
        return geometry_;
    }
    const ChainState& state() const noexcept
    {
        return state_;
    }
    /// Tamaño que necesita el contenido con la densidad y el zoom actuales.
    int contentWidth() const noexcept
    {
        return geometry_.width;
    }
    int contentHeight() const noexcept
    {
        return geometry_.height;
    }
    /// Qué hay bajo el punto (coordenadas del lienzo), con la tolerancia de un dedo.
    Hit hitAt(IPoint p) const;
    int edgeTolerance() const;

    // --- WS-080: miniaturas y medidores por nodo ---
    /// Miniatura del editor de un plugin (imagen nula = la quita). WS-210: sólo se pinta con los módulos altos
    /// (`setTallModules(true)`); si no, la identidad es el dibujo de trazo por familia (como en el Rack).
    void setThumbnail(PluginId plugin, juce::Image image);
    [[nodiscard]] bool hasThumbnail(PluginId plugin) const;
    /// WS-210: módulos altos con miniatura (botón «Miniaturas» de la Cadena). Sólo a 100 % o más; en la vista general
    /// se ignora. Recalcula la geometría.
    void setTallModules(bool tall);
    [[nodiscard]] bool tallModules() const noexcept
    {
        return tallModules_;
    }
    /// WS-210: ¿se pinta ahora la imagen del editor de `node`? (módulo alto con imagen en la caché.) Sin imagen se
    /// pinta el dibujo de familia.
    [[nodiscard]] bool paintsThumbnail(NodeId node) const;
    /// Nivel de salida del plugin (`nullopt` = la fuente no lo publica: no se dibuja medidor). Devuelve true si cambió
    /// lo que se ve; entonces repinta sólo el rectángulo del medidor de ese nodo.
    bool setLevel(PluginId plugin, std::optional<MeterLevels> level);
    [[nodiscard]] std::optional<MeterLevels> levelOf(PluginId plugin) const;
    /// Rectángulo del medidor de un nodo (coordenadas del lienzo); vacío si no tiene.
    [[nodiscard]] IRect meterRect(NodeId node) const;

    /// WS-124: texto del estado vacío (canal sin plugins); vacío = no se dibuja. Se pinta bajo los nodos.
    void setEmptyHint(const juce::String& text);
    const juce::String& emptyHint() const noexcept
    {
        return emptyHint_;
    }
    /// WS-124: rectángulo del texto del estado vacío (coordenadas del lienzo; vacío si no hay). Cabe en el ancho
    /// visible.
    juce::Rectangle<int> emptyHintRect() const;
    void setEmptyHintWidth(int width); ///< ancho visible del lienzo (lo fija la vista)
    /// WS-124: pulsación larga (mantener pulsado sin moverse `kLongPressMs`) sobre un nodo, un puerto o un cable. Es el
    /// «tooltip» que no depende de hover. El toque que la termina no cuenta como toque normal.
    static constexpr int kLongPressMs = 500;
    /// Lo que hace el temporizador al vencer; las pruebas lo llaman a mano. true si había algo que explicar.
    bool triggerLongPress(const Hit& hit);
    /// WS-194: en el modo «?», la burbuja explica lo que hay bajo el puntero: el nodo (su tipo, con su nombre) o el
    /// cable; sobre el fondo da nullopt y sale el texto general del lienzo (`chain.canvas`).
    [[nodiscard]] std::optional<help::PointHelp> helpAt(juce::Point<int> local) const override;
    /// WS-194: zona del lienzo (sus coordenadas) que la burbuja no debe tapar, p. ej. el inspector lateral; la pone la
    /// vista. Vacía = ninguna.
    std::function<juce::Rectangle<int>()> helpAvoid;

    // --- WS-155: ojo («ver en ventana flotante») de cada nodo Plugin ---
    /// Ventanas flotantes abiertas (no se posee; nullptr = ninguna). Repone los ojos: el abierto se pinta en ámbar.
    void setFloating(const FloatingSet* floating);
    /// ¿Tiene el plugin editor propio? Sin esta función (o sin dato) el ojo se ofrece y el motor decide al abrir.
    std::function<EditorKnowledge(const ChainNodeView&)> editorLookup;
    /// El ojo de un nodo (nullptr si el nodo no lo lleva ahora: no es plugin o la vista general lo oculta).
    [[nodiscard]] IconButton* eyeFor(NodeId node);
    [[nodiscard]] EyeStatus eyeStatusOf(NodeId node) const;
    std::function<void(PluginId)> onEye; ///< un toque en el ojo: abrir o cerrar la ventana flotante del plugin

    // --- WS-180 (d): el nodo de plugin es el módulo de la dirección A ---
    /// Estado de la tarjeta de un plugin (cargando, fallido, inactivo...) tal como lo ve el Rack; sin él, sólo se
    /// distingue activo, en bypass y faltante.
    std::function<CardState(const ChainNodeView&)> stateLookup;
    /// Un toque en la celda del bypass (LED + «ON»/«BYP») de un nodo Plugin: pasa a bypass o lo quita. No cambia la
    /// selección ni el borrador de conexión.
    std::function<void(PluginId)> onBypass;
    /// La celda del bypass de un nodo (nullptr si el nodo no la lleva ahora).
    [[nodiscard]] IconButton* bypassFor(NodeId node);
    /// WS-204: un toque en la celda «KEY» de un nodo Plugin que admite key: abre «Key desde…».
    std::function<void(PluginId)> onKeyCell;
    /// La celda «KEY» de un nodo (nullptr si no la lleva ahora: no admite key, no es plugin o es la vista general).
    [[nodiscard]] ModuleKeyCell* keyCellFor(NodeId node);
    /// WS-163 (a): un toque en el selector «Ent 2 ▾» de la Entrada: abre las entradas del dispositivo.
    std::function<void()> onPatchCell;
    /// El selector de la Entrada (nullptr si el canal es un bus o la vista general lo oculta).
    [[nodiscard]] ModulePatchCell* patchCellFor(NodeId node);
    // --- WS-214: el nodo SALIDA (el fin de canal, antes «FIN») enseña la salida del canal como selector ---
    /// El texto del selector («Va a: Sal 1-2», el mismo que el de la celda «Va a» de la columna) y si SHOW lo atenúa.
    void setRouteText(const juce::String& text);
    /// Un toque en el selector: abre la lista «Va a».
    std::function<void()> onRouteCell;
    /// El selector del fin de canal (nullptr si el nodo no es el fin o la vista general lo oculta).
    [[nodiscard]] ModulePatchCell* routeCellFor(NodeId node);
    /// WS-228: nombre accesible del selector de salida, con la latencia del canal.
    [[nodiscard]] juce::String routeAccessibleName() const;
    // --- WS-214: línea de sólo lectura con la ganancia de entrada, en la Entrada ---
    /// `shown` = la ganancia de entrada del canal no es 0 dB (y el motor publica las claves): la Entrada enseña «+6,0
    /// dB» en su banda y la geometría reserva su zona. Cambiar `shown` recalcula la geometría; cambiar el valor
    /// repinta.
    struct InputGainLine
    {
        bool shown = false;
        float db = 0.0f;
    };
    void setInputGainLine(const InputGainLine& line);
    [[nodiscard]] bool inputGainLineShown() const noexcept
    {
        return gainLine_;
    }
    /// WS-163 (a): dónde se pinta el rótulo del ⊕ de un nodo («2 ramas · PDC +1,4 ms»); vacío si no lleva.
    [[nodiscard]] IRect joinLabelOf(NodeId node) const;
    /// WS-166 (b): de qué nodo sale cada envío con toma intermedia (la entrada, un plugin o una unión): el lienzo de la
    /// Consola no dibuja los envíos (viven en la columna), así que el nodo del que salen lleva una marca bajo él («↗
    /// Reverb»).
    void setTapMarkers(std::vector<TapMarkerSpec> markers);
    [[nodiscard]] const std::vector<TapMarkerSpec>& tapMarkers() const noexcept
    {
        return tapMarkers_;
    }
    /// Dónde se pinta la marca del nodo (coordenadas del lienzo, en el hueco bajo él); vacío si no lleva o es la vista
    /// general.
    [[nodiscard]] IRect tapMarkerRectOf(NodeId node) const;
    /// Estado de tarjeta con el que se pinta el nodo (Active para los nodos que no son plugin).
    [[nodiscard]] CardState cardStateOfNode(NodeId node) const;
    /// Cuántas veces se han recalculado los trazados de los cables (al cambiar grafo, zoom o tema; nunca al pintar ni
    /// al seleccionar): las pruebas comprueban que pintar no los recalcula.
    [[nodiscard]] int cableRebuilds() const noexcept
    {
        return cableRebuilds_;
    }
    /// Rectangulo de la etiqueta («+1,4 ms» o «SC») del cable `index` (vacio si no lleva).
    [[nodiscard]] juce::Rectangle<int> edgeLabelRect(std::size_t index) const
    {
        return index < cables_.size() ? cables_[index].labelRect : juce::Rectangle<int>();
    }

    std::function<void(const Hit&)> onHit;
    std::function<bool(const Hit&)> onLongPress; ///< WS-124: true si mostró algo (el toque que la termina no actúa)
    std::function<void(float)> onMagnify;        ///< pellizco: factor de escala del evento

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMagnify(const juce::MouseEvent&, float scaleFactor) override;

protected:
    void styleChanged() override;

private:
    void recompute();
    void syncEyes();             ///< WS-155: crea, coloca y repone los ojos según la geometría y las ventanas abiertas
    void rebuildCables();        ///< WS-180 (d): precalcula los trazados de los cables (al cambiar grafo, zoom o tema)
    void rebuildSelectedCable(); ///< ... y el del seleccionado (más grueso, con halo)
    void paintMeter(juce::Graphics& g, const IRect& box, const MeterLevels& level) const;
    void paintEdge(juce::Graphics& g, std::size_t index, bool selected) const;
    void paintEdgeLabel(juce::Graphics& g, std::size_t index, bool selected) const;
    [[nodiscard]] std::uint32_t cableColour(CableKind kind, bool selected) const;
    void paintNode(juce::Graphics& g, const ChainNodeView& node, const ChainNodeBox& box) const;
    void paintPorts(juce::Graphics& g, const ChainNodeView& node, const ChainNodeBox& box) const;
    void paintJoin(juce::Graphics& g, const ChainNodeView& node, const ChainNodeBox& box) const; ///< WS-163 (a): ⊕
    /// WS-210: la miniatura del editor (o el dibujo de familia a este tamaño) en la caja de identidad del módulo alto.
    void paintBigIdentity(juce::Graphics& g, const ChainNodeView& node, const IRect& area, CardState state) const;

    struct HoldTimer : juce::Timer
    {
        std::function<void()> fn;
        void timerCallback() override
        {
            stopTimer();
            if (fn)
                fn();
        }
    };

    ChainState state_;
    ChainGeometry geometry_;
    HoldTimer hold_;                        ///< WS-124
    Hit holdHit_;                           ///< WS-124: sobre qué se pulsó
    bool holdFired_ = false;                ///< WS-124: la pulsación larga ya actuó: el mouseUp no es un toque
    juce::String emptyHint_;                ///< WS-124
    int hintAreaWidth_ = 0;                 ///< WS-124
    std::vector<TapMarkerSpec> tapMarkers_; ///< WS-166 (b)
    double zoom_ = 1.0;
    NodeId selectedNode_;
    int selectedEdge_ = -1;
    NodeId draftSource_;
    bool locked_ = false;
    juce::Point<int> downScreen_;
    std::unordered_map<std::uint32_t, juce::Image> thumbs_;                       ///< WS-080: por PluginId
    bool tallModules_ = false;                                                    ///< WS-210
    std::unordered_map<std::uint32_t, MeterLevels> levels_;                       ///< WS-080: por PluginId
    const FloatingSet* floating_ = nullptr;                                       ///< WS-155
    std::unordered_map<std::uint32_t, std::unique_ptr<ModuleEyeCell>> eyes_;      ///< WS-155: por PluginId
    std::unordered_map<std::uint32_t, EyeStatus> eyeStatus_;                      ///< WS-155: por PluginId
    std::unordered_map<std::uint32_t, std::unique_ptr<ModuleBypassCell>> bypass_; ///< WS-180 (d): por PluginId
    std::unordered_map<std::uint32_t, std::unique_ptr<ModuleKeyCell>> keys_;      ///< WS-204: por PluginId
    std::unique_ptr<ModulePatchCell> patch_;                                      ///< WS-163 (a): la Entrada
    std::unique_ptr<ModulePatchCell> route_;                                      ///< WS-214: el fin de canal
    juce::String routeText_;                                                      ///< WS-214
    bool gainLine_ = false;                                                       ///< WS-214
    float gainLineDb_ = 0.0f;                                                     ///< WS-214
    std::unordered_map<std::uint32_t, CardState> cardState_;                      ///< WS-180 (d): por PluginId
    int radius_ = 2;                                                              ///< radio de las esquinas del tema
    int cableRebuilds_ = 0;
    bool computed_ = false; ///< `recompute()` ya corrió al menos una vez

    /// WS-180 (d): trazado precalculado de un cable (índice = el de `ChainState::edges`; sin cable si falta un
    /// extremo).
    struct CableCache
    {
        bool valid = false;
        CableKind kind = CableKind::Main;
        juce::Path centre;  ///< la curva (de centro a centro de los puertos)
        juce::Path chevron; ///< la punta sin trazar
        juce::Path body;    ///< el trazo ya relleno (con su grosor y, si toca, a trazos)
        juce::Path arrow;   ///< punta abierta en la entrada
        juce::Rectangle<int> bounds;
        juce::String label; ///< retardo del PDC o «SC»; vacío si no lleva
        juce::Rectangle<int> labelRect;
    };
    std::vector<CableCache> cables_;
    juce::Path selectedBody_, selectedHalo_, selectedArrow_; ///< el cable seleccionado
};

// Panel lateral con texto y botones apilados (envío, cable o nodo seleccionado).
class ChainSidePanel : public WsComponent
{
public:
    ChainSidePanel();

    void clear();
    void addLine(const juce::String& text, bool bold = false, bool mono = false, int maxLines = 1);
    /// WS-308: línea «rótulo: valor (aclaración)» por piezas (el valor en la fuente monoespaciada).
    void addLabelValueLine(const LabelValueText& line, int maxLines = 1);
    /// Varios botones en una fila de igual ancho. Devuelve el primero; los demás siguen en el orden dado.
    WsButton& addButtons(const std::vector<std::pair<juce::String, std::function<void()>>>& buttons);
    WsButton& addButton(const juce::String& text, std::function<void()> onClick)
    {
        return addButtons({{text, std::move(onClick)}});
    }
    int idealHeight() const;
    int buttonCount() const noexcept
    {
        return static_cast<int>(buttons_.size());
    }
    WsButton* button(int index)
    {
        return buttons_[static_cast<std::size_t>(index)].get();
    }
    /// Textos de las líneas, en orden (para las pruebas).
    std::vector<juce::String> lineTexts() const;

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    struct Item
    {
        juce::String text;
        bool bold = false;
        bool mono = false;
        bool labelValue = false; ///< WS-308: se pinta por piezas (`line`)
        LabelValueText line;
        int maxLines = 1;
        std::vector<int> buttons; ///< vacío = línea de texto
    };
    int itemHeight(const Item& item) const;

    std::vector<Item> items_;
    std::vector<std::unique_ptr<WsButton>> buttons_;
};

// Panel emergente propio (no una ventana): título, lista de opciones de al menos un objetivo táctil de alto y
// "Cancelar". Tapa la vista con un velo; tocar el velo cancela.
/// Texto de la línea de meta de un módulo de plugin que no está activo ni en bypass («Cargando… (en seco)», «Falta el
/// plugin», «No se pudo cargar», «Límite de Free»); vacío si no hay. WS-204: lo prueban los módulos con celda «KEY».
[[nodiscard]] juce::String stateCaption(CardState state, bool missing);
/// Las variantes de ese texto, de la más completa a la más corta (la vista pinta la primera que cabe en la meta).
[[nodiscard]] std::vector<juce::String> stateCaptionOptions(CardState state, bool missing);

class ChainChoicePanel : public WsComponent
{
public:
    ChainChoicePanel();

    /// `message` (WS-090) es un texto de varias líneas bajo el título, p. ej. lo que se llevaría quitar un bus.
    void setContent(const juce::String& title, std::vector<ChoiceEntry> entries, juce::Point<int> anchor,
                    const juce::String& message = {});
    const juce::String& message() const noexcept
    {
        return message_;
    }
    const juce::String& title() const noexcept
    {
        return title_;
    }
    const std::vector<ChoiceEntry>& entries() const noexcept
    {
        return entries_;
    }
    juce::Rectangle<int> boxBounds() const noexcept
    {
        return box_;
    }

    std::function<void(const std::string&)> onChoose;
    std::function<void()> onCancel;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

protected:
    void styleChanged() override;

private:
    class Rows : public juce::Component
    {
    public:
        void paint(juce::Graphics&) override
        {
        }
    };
    void rebuild();

    juce::TextLayout messageLayout(int width) const;

    juce::String title_, message_;
    std::vector<ChoiceEntry> entries_;
    juce::Point<int> anchor_;
    juce::Rectangle<int> box_, titleArea_, messageArea_;
    juce::Viewport viewport_;
    Rows rows_;
    std::vector<std::unique_ptr<WsButton>> buttons_;
    WsButton cancel_{tr("app.shell.action.cancel")};
};

// WS-124: hoja «?» con los tipos de nodo de la Cadena (título, frase corta, explicación y mini-diagrama de cada uno) y
// la referencia al capítulo del manual. Panel propio dentro de la vista (no una ventana); tocar fuera o «Cerrar» la
// cierra.
class ChainHelpSheet : public WsComponent
{
public:
    ChainHelpSheet();

    juce::Rectangle<int> boxBounds() const noexcept
    {
        return box_;
    }
    int entryCount() const
    {
        return static_cast<int>(allNodeHelp().size());
    }
    WsButton& closeButton() noexcept
    {
        return close_;
    }
    /// Alto que necesita el contenido (todos los tipos) con el ancho actual de la hoja.
    int contentHeight() const noexcept
    {
        return content_.getHeight();
    }

    std::function<void()> onClose;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

protected:
    void styleChanged() override;

private:
    class Content : public juce::Component
    {
    public:
        explicit Content(ChainHelpSheet& owner) : owner_(owner)
        {
        }
        void paint(juce::Graphics&) override;
        /// Alto con el ancho dado; si `g` no es nulo, además dibuja.
        int layout(int width, juce::Graphics* g) const;

    private:
        ChainHelpSheet& owner_;
    };

    juce::Rectangle<int> box_, titleArea_, manualArea_;
    juce::Viewport viewport_;
    Content content_{*this};
    WsButton close_{tr("app.chain.close")};
};

// Vista Cadena/Grafo (ADR-0006 §6, WS-044): el canal elegido como nodos en columnas y cables, editable con
// toques. Sólo habla con IRackSource. Conectar es en dos toques (salida y luego entrada; Esc o tocar vacío cancela);
// el menú "..." de cada nodo y el selector de destino de un envío son paneles propios dentro de la vista (no ventanas),
// así que son táctiles y no dependen de hover ni de clic derecho. Con el modo SHOW activo los comandos de routing se
// ven atenuados y, al tocarlos, el motor responde que están bloqueados.
class ChainView : public WsComponent, private juce::Timer
{
public:
    explicit ChainView(IRackSource& source);
    ~ChainView() override;
    ChainView(const ChainView&) = delete;
    ChainView& operator=(const ChainView&) = delete;

    /// Muestra otro canal (si no existe, el primero). Limpia selección, borrador de conexión y paneles.
    void setChannel(ChannelId channel);
    ChannelId channel() const noexcept
    {
        return channel_;
    }
    /// Relee el grafo de la fuente (la vista del Rack lo llama cuando cambia este canal o el modo SHOW).
    void refresh();
    /// WS-163 (b): una creación de envío pendiente que el motor no confirmó vuelve a −∞ (la llama el temporizador).
    void expirePendingSends()
    {
        column_.expirePending();
        receives_.expirePending();
    }

    // Acciones: las llaman los botones, el lienzo, las acciones de captura y las pruebas.
    void stepChannel(int delta);
    void selectNode(NodeId node);
    void selectEdge(int edgeIndex);
    void clearSelection();
    void tapOutPort(NodeId node);
    void tapInPort(NodeId node, InputPort port);
    void cancelConnect();
    void openMenu(NodeId node);
    /// WS-180 (d): la celda del bypass del nodo (LED + «ON»/«BYP»): lo mismo que «Bypass» del menú del nodo, un toque.
    /// No cambia la selección ni el borrador de conexión; sigue operativo con SHOW (como en el menú).
    void toggleBypass(NodeId node);
    /// WS-180 (d): un toque en la celda ON/BYP o en el ojo de `node`. Con una conexion armada esas celdas no actuan y
    /// el toque vale como el del cuerpo (`cellTapFor`): conecta o cancela y selecciona. true si lo trato asi.
    bool cellTapAsBody(NodeId node);
    /// WS-163 (b): «Va a» de la columna: la lista de salidas del dispositivo (`routeEntries`). Elegir una manda UNA
    /// orden (`applyRoute`); la vigente no manda nada. Con SHOW la lista sale atenuada y explica el bloqueo.
    void openRoutePicker();
    /// WS-166 (a): «+ Nuevo grupo…» de «Va a»: pide el nombre (propone «Grupo N») y crea el grupo con este canal dentro
    /// en UNA orden (`addGroupFrom`).
    void beginNewGroup();
    /// WS-163 (b): teclear el nivel del fader del canal (`bus` sin valor) o de la fila de envío de `bus` (campo de
    /// texto propio dentro de la vista; «−12», «-12,5 dB», «−∞»). Aceptar aplica lo mismo que soltar el fader.
    void openLevelEntry(ChannelId bus = {});
    /// WS-163 (c): lo mismo para la fila de `emitter` hacia `bus` (el panel «Recibe de» manda el envío de otro canal).
    void openLevelEntry(ChannelId emitter, ChannelId bus);
    /// WS-163 (b): lo que hace soltar (o teclear) el nivel de la fila de `bus`: con envío cambia su nivel; sin él, crea
    /// UN envío post-fader con ese nivel (`addSend`), salvo que sea −∞ (no se crea nada).
    void applySendLevel(ChannelId bus, float db, bool released);
    /// WS-163 (c): lo mismo para el envío de `emitter` hacia `bus` (la fila del panel «Recibe de»).
    void applySendLevel(ChannelId emitter, ChannelId bus, float db, bool released);
    /// WS-163 (c): «+ Bus de efecto» de la columna: pide a quien envuelve la vista (`onRequestEffectBus`) la biblioteca
    /// en modo «bus nuevo desde este canal»; tocar un plugin crea bus, plugin y envío en UNA orden y la fila nueva sale
    /// a −∞. Con SHOW dice el motivo y no pide nada; sin quien responda, tampoco hace nada.
    void addEffectBus();
    /// WS-163 (c): el panel «Recibe de» de la Cadena de un bus (una fila por canal que puede mandarle). Se abre con un
    /// toque en el bloque «RECIBE DE» de la Entrada del bus; no en un canal normal.
    void openReceives();
    void closeReceives();
    /// Un toque en la Entrada de un bus abre «Recibe de» (true); en otro nodo, nada (false).
    bool tapReceives(NodeId node);
    /// WS-204: «Key desde…» del plugin `plugin`: la lista de canales que pueden darle la key (`keySourceEntries`).
    /// Elegir uno crea el envío pre-fader a 0 dB del canal a la key (y quita el anterior); «—» la quita. Con SHOW la
    /// lista se ve atenuada y explica el bloqueo.
    void openKeyPicker(PluginId plugin);
    /// WS-204: un toque en la celda «KEY» o en el puerto key de `node` (sin conexión armada). true si abrió la lista.
    bool tapKeyCell(NodeId node);
    /// WS-163 (a): «Ent 2 ▾» de la Entrada: la lista de entradas del dispositivo (`inputPatchChoices`). Elegir una
    /// pone el patch con una sola orden (`setChannelPatch`); si cambia el ancho (mono/estéreo) avisa antes de qué
    /// plugins se reiniciarán y pide confirmar. Con SHOW la lista sale atenuada y explica el bloqueo.
    void openPatchPicker();
    /// Un toque en el selector de la Entrada. true si abrió la lista.
    bool tapPatchCell();
    void closeOverlay();
    /// Elige una entrada del panel abierto (menú del nodo o selector de destino). false si no hay panel o la entrada
    /// no existe.
    bool chooseEntry(const std::string& id);
    void removeSelectedEdge();
    void returnToLinear();
    /// "+ Plugin": con `onRequestAddPlugin` (el Rack abre la biblioteca en modo elegir) lo pide a quien lo envuelve;
    /// sin él añade un plugin de relleno por `IRackSource::addPlugin` (fuente simulada). Con SHOW activo responde
    /// Locked. WS-203: `place` = «+ Rama en paralelo» / «+ Plugin detrás» del menú de un nodo (el plugin nuevo se
    /// conecta con una sola orden `plugin.load {place}`); sin él, el Rack decide (hueco o antes del fader).
    void addPluginNode(std::optional<PluginPlace> place = std::nullopt);
    /// El usuario eligió en la biblioteca: el primer plugin nuevo que muestre el estado se selecciona (con el motor
    /// real llega con el delta, después de volver).
    void finishAddPlugin();
    /// El usuario salió de la biblioteca sin elegir.
    void cancelAddPlugin();
    /// "Abrir" en el panel de un plugin: pide la pantalla del plugin (WS-032) por `onOpenPlugin`.
    void openPlugin(PluginId plugin);
    /// Pasa el envío de pre a post-fader o al revés (`send.set` con `pre`).
    void toggleSendPre(NodeId send);
    /// WS-163 (b): M, Post/Pre y quitar de una fila de la columna. M vale con SHOW (mezcla); lo demás, no.
    void toggleSendMute(ChannelId bus);
    void toggleSendPreOf(ChannelId bus);
    void removeSendOf(ChannelId bus);
    /// WS-166 (b): «⋯» de una fila de envío (de `emitter` a `bus`): abre SÓLO el menú «Toma» (no selecciona nada ni
    /// deja otro panel debajo, WS-213). Elegir una toma manda `send.set {from}` (una orden); con SHOW las opciones se
    /// ven atenuadas con el motivo.
    void openSendTapMenu(ChannelId emitter, ChannelId bus);
    /// WS-166 (b): el aviso previo de latencia de «Va a» está abierto (Cancelar o Cambiar).
    [[nodiscard]] bool routeLatencyWarningOpen() const noexcept
    {
        return routeLatencyWarning_;
    }
    /// WS-163 (c): lo mismo sobre el envío de `emitter` a `bus` (filas de «Recibe de»).
    void toggleSendMute(ChannelId emitter, ChannelId bus);
    void toggleSendPreOf(ChannelId emitter, ChannelId bus);
    void removeSendOf(ChannelId emitter, ChannelId bus);
    /// Quita una key que manda este canal (`send.remove` del envío a la key). Con SHOW, avisa del motivo.
    void removeKey(NodeId send);
    /// "Ajustar a pantalla": el mayor zoom con el que el grafo cabe entero. Si ni a 100 % cabe, pasa a la vista general
    /// (zoom < 100 %, sin puertos ni menús; tocar un nodo vuelve a 100 % centrado en él). Si ni a `kMinOverviewZoom`
    /// cabe, se queda en ese mínimo y avisa de que hay que desplazarlo. Vuelve al origen del lienzo.
    void fitToScreen();
    /// Sale de la vista general a 100 % centrando y seleccionando `focus`.
    void leaveOverview(NodeId focus);
    bool overview() const noexcept
    {
        return overviewZoom_ > 0.0;
    }
    double zoomFactor() const noexcept
    {
        return overviewZoom_ > 0.0 ? overviewZoom_ : kZoomLevels[zoomLevel_];
    }
    /// WS-090: "Quitar bus" / "Quitar canal". Con envíos, cables key o plugins pide confirmación en un panel propio
    /// (Mantener / Quitar); bloqueado en SHOW, con el motivo. Tras quitar, la vista pasa al
    /// canal anterior.
    void requestRemoveChannel();
    /// Responde al panel de confirmación abierto por `requestRemoveChannel` (lo que harían sus botones).
    bool confirmRemoval(bool remove);
    /// Plan vigente del canal mostrado (textos y bloqueos).
    RemovePlan removePlan() const;
    void setZoomLevel(int index);
    /// WS-080: pellizco (factor de escala de `mouseMagnify`). Cada ~25 % acumulado sube o baja un nivel de zoom;
    /// pellizcar hacia dentro en 100 % pasa a "Ajustar a pantalla".
    void pinch(double factor);
    /// WS-080: lee de la fuente el nivel de cada plugin del canal y repinta sólo los medidores que cambiaron. Lo llama
    /// el temporizador de 30 Hz mientras la vista está visible; las pruebas lo llaman a mano. Devuelve cuántos
    /// cambiaron.
    int pollMeters();
    /// WS-080: pide las miniaturas que faltan (`plugin.thumbnail`, sólo con la preferencia activa) y pasa al lienzo las
    /// que ya llegaron. Reutiliza ThumbnailCache y ThumbnailRequests de WS-073.
    void syncThumbnails();
    /// Preferencia «Miniaturas de los plugins» (Ajustes). Sin ella, la caja de identidad es siempre el dibujo de
    /// familia y no se pide ninguna imagen.
    void setShowThumbnails(bool show);
    bool showThumbnails() const noexcept
    {
        return showThumbnails_;
    }
    ThumbnailCache& thumbnailCache() noexcept
    {
        return thumbCache_;
    }
    /// WS-210: botón «Miniaturas» junto al zoom. Encendido, los módulos de plugin son más altos y enseñan la captura de
    /// su editor (o el dibujo de familia si no hay). `notify` avisa a `onThumbsToggled` (quien guarda la preferencia);
    /// la vista que la restaura al crearse no avisa. Vale con SHOW (es una opción de vista).
    void setChainThumbnails(bool on, bool notify = false);
    [[nodiscard]] bool chainThumbnails() const noexcept
    {
        return chainThumbs_;
    }
    IconButton& thumbnailsButton() noexcept
    {
        return thumbs_;
    }
    /// WS-210: el botón cambió de estado por un toque del usuario (el Rack lo guarda en `ui-prefs.json`).
    std::function<void(bool)> onThumbsToggled;
    /// Desplaza el lienzo (capturas que enseñen otra zona).
    void scrollTo(int x, int y);

    // --- WS-124: qué es cada nodo ---
    /// Globo de ayuda (pulsación larga): explica un nodo o un cable key sin seleccionarlo. Se cierra solo a los
    /// `kHelpBubbleMs`, con otro toque, al cambiar de canal o con Esc.
    static constexpr int kHelpBubbleMs = 5000;
    void showNodeHelp(NodeId node);
    void showEdgeHelp(int edgeIndex);
    void dismissHelpBubble();
    bool helpBubbleVisible() const noexcept
    {
        return bubbleVisible_;
    }
    const juce::String& helpBubbleTitle() const noexcept
    {
        return bubbleTitle_;
    }
    const juce::String& helpBubbleText() const noexcept
    {
        return bubbleText_;
    }
    juce::Rectangle<int> helpBubbleBounds() const noexcept
    {
        return bubbleRect_;
    }
    /// Botón «?» de la cabecera y su hoja de tipos de nodo.
    void openHelpSheet();
    void closeHelpSheet();
    bool helpSheetOpen() const noexcept
    {
        return helpSheetOpen_;
    }
    IconButton& helpButton() noexcept
    {
        return help_;
    }
    ChainHelpSheet& helpSheet() noexcept
    {
        return helpSheet_;
    }
    /// Texto del estado vacío que se está dibujando (vacío si el canal ya tiene plugins).
    const juce::String& emptyHint() const noexcept
    {
        return canvas_.emptyHint();
    }
    /// Resultado de tocar el punto del lienzo (coordenadas del lienzo), por el mismo camino que un toque real.
    void tapCanvas(int x, int y);

    // Consultas
    const ChainState& state() const noexcept
    {
        return state_;
    }
    /// WS-048 (b): latencia del canal frente al presupuesto, y dónde se dibuja la barra (vacío si no hay o no cabe).
    const BudgetBar& budget() const noexcept
    {
        return budget_;
    }
    juce::Rectangle<int> budgetBounds() const noexcept
    {
        return budgetArea_;
    }
    NodeId selectedNode() const noexcept
    {
        return selectedNode_;
    }
    int selectedEdge() const noexcept
    {
        return selectedEdge_;
    }
    bool connecting() const noexcept
    {
        return draft_.active();
    }
    NodeId connectSource() const noexcept
    {
        return draft_.source();
    }
    bool overlayOpen() const noexcept
    {
        return overlayOpen_;
    }
    const std::vector<ChoiceEntry>& overlayEntries() const noexcept
    {
        return overlay_.entries();
    }
    bool showLocked() const noexcept
    {
        return showMode_;
    }
    int zoomLevel() const noexcept
    {
        return zoomLevel_;
    }
    bool sidePanelVisible() const noexcept
    {
        return side_.isVisible();
    }
    const ChainGeometry& geometry() const noexcept
    {
        return canvas_.geometry();
    }
    ChainCanvas& canvas() noexcept
    {
        return canvas_;
    }
    /// WS-163 (b): reparto del ancho entre el lienzo, el panel de la selección y la columna (ver `splitChainWidth`).
    const ChainWidthSplit& widthSplit() const noexcept
    {
        return split_;
    }
    ChainSidePanel& sidePanel() noexcept
    {
        return side_;
    }
    ChainChoicePanel& choicePanel() noexcept
    {
        return overlay_;
    }
    IconButton& closeButton() noexcept
    {
        return close_;
    }
    IconButton& previousButton() noexcept
    {
        return prev_;
    }
    IconButton& nextButton() noexcept
    {
        return next_;
    }
    IconButton& toLinearButton() noexcept
    {
        return toLinear_;
    }
    IconButton& zoomOutButton() noexcept
    {
        return zoomOut_;
    }
    IconButton& zoomInButton() noexcept
    {
        return zoomIn_;
    }
    IconButton& addPluginButton() noexcept
    {
        return addPlugin_;
    }
    /// WS-163 (b): la columna «Salida y envíos» y el campo para teclear un nivel.
    ChainOutputColumn& column() noexcept
    {
        return column_;
    }
    TextEntryPanel& levelEntry() noexcept
    {
        return levelEntry_;
    }
    /// WS-163 (c): el panel «Recibe de».
    ChainReceivesPanel& receives() noexcept
    {
        return receives_;
    }
    IconButton& fitButton() noexcept
    {
        return fit_;
    }
    IconButton& removeChannelButton() noexcept
    {
        return removeChannel_;
    }
    /// Esperando a que la biblioteca devuelva el plugin elegido (entre `addPluginNode()` y `finishAddPlugin()`).
    bool awaitingNewPlugin() const noexcept
    {
        return awaitingPlugin_;
    }
    /// Alto de la banda superior (WS-142: una sola; antes dos).
    int bandsHeight() const;
    /// WS-142: dónde se dibujan el título «Canal 2 · Bajo DI», la línea de ruta/latencia y el zoom (para las medidas).
    juce::Rectangle<int> titleBounds() const noexcept
    {
        return titleArea_;
    }
    juce::Rectangle<int> infoBounds() const noexcept
    {
        return infoArea_;
    }
    /// WS-320: el texto de la línea de estado tal como se pinta (rótulo en versales; los dos puntos sólo en MODO SHOW).
    juce::String infoLineText() const;
    juce::Rectangle<int> zoomBounds() const noexcept
    {
        return zoomArea_;
    }
    /// Línea de estado fija abajo a la izquierda del lienzo (ruta/latencia y presupuesto); vacía si no hay texto.
    juce::Rectangle<int> statusBounds() const noexcept
    {
        return statusArea_;
    }
    /// WS-163 (a): el rótulo de estado no se pinta mientras hay una lista o la hoja de ayuda abiertas (taparía su
    /// última opción, «Cancelar»). WS-163 (c): ni con el panel «Recibe de» abierto (con SHOW pisaba su esquina).
    bool statusShown() const noexcept
    {
        return !statusArea_.isEmpty() && !overlayOpen_ && !helpSheetOpen_ && !receives_.isOpen();
    }
    const juce::String& titleString() const noexcept
    {
        return titleText_;
    }

    std::function<void(CommandResult, const juce::String&)> onResult; ///< resultado + texto si fue Ok
    /// WS-253 (b), ronda 5: true sólo mientras `onResult` informa de un resultado cuyo motivo la Cadena YA dijo, más
    /// concreto, en la línea de motivo (SHOW activo al tocar una salida): quien lo recibe no repite el texto genérico.
    [[nodiscard]] bool resultExplained() const noexcept
    {
        return resultExplained_;
    }
    std::function<void(const juce::String&, NoticeClass)> onStatus;
    std::function<void()> onClose; ///< volver al Rack
    /// WS-044 (b): "+ Plugin" pide elegir un plugin de la biblioteca para este canal (el Rack abre la pantalla Plugins
    /// en modo elegir). WS-203: con colocación («+ Rama en paralelo», «+ Plugin detrás») el Rack la lleva a la
    /// biblioteca; sin ella decide él (hueco tras el nodo seleccionado, o antes del fader en un canal con ramas).
    std::function<void(ChannelId, std::optional<PluginPlace>)> onRequestAddPlugin;
    /// WS-044 (b): "Abrir" en el panel de un plugin: el Rack muestra la pantalla del plugin.
    std::function<void(PluginId)> onOpenPlugin;
    /// WS-163 (c): «+ Bus de efecto» pide elegir un plugin en la biblioteca para un bus nuevo que recibe de este canal
    /// (el Rack abre la biblioteca en modo `newEffectBus`).
    std::function<void(ChannelId)> onRequestEffectBus;
    /// WS-155: ojo de un nodo Plugin: abrir o cerrar su ventana flotante sin salir de la Cadena ni cambiar la
    /// selección.
    std::function<void(PluginId)> onToggleEye;
    /// WS-209 (a): se seleccionó un nodo Plugin (el Rack lo anota como último plugin tocado del canal).
    std::function<void(PluginId)> onPluginSelected;
    /// WS-155: ventanas flotantes abiertas (para pintar en ámbar el ojo de las que lo están). No se posee.
    void setFloating(const FloatingSet* floating);

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void paintBudget(juce::Graphics& g) const; // WS-048 (b)
    void paintStatus(juce::Graphics& g) const; // WS-142: línea de estado fija del lienzo
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void visibilityChanged() override;

protected:
    void styleChanged() override;

private:
    void timerCallback() override;
    void report(CommandResult result, const juce::String& okText = {});
    void say(const juce::String& text, NoticeClass cls);
    void applyState();
    void layoutCanvas();
    void updateSidePanel();
    OutputColumnData columnData() const; ///< WS-163 (b): lo que enseña la columna con el estado de ahora
    ReceivesData receivesData() const;   ///< WS-163 (c): lo que enseña «Recibe de»
    void wireColumn();
    void wireReceives();
    /// Creación de envío pendiente de la fila (emisor, bus): la columna la lleva por bus; «Recibe de», por emisor.
    bool rowPending(ChannelId emitter, ChannelId bus);
    void markRowPending(ChannelId emitter, ChannelId bus, float db);
    void clearRowPending(ChannelId emitter, ChannelId bus);
    void showOverlay(const juce::String& title, std::vector<ChoiceEntry> entries,
                     std::function<void(const std::string&)> pick, NodeId anchor, const juce::String& message = {},
                     std::optional<juce::Point<int>> at = std::nullopt);
    /// WS-166 (b): pide confirmación antes de cambiar «Va a» cuando eso cambia la latencia de un grupo de salidas.
    void confirmRouteLatency(const RouteEntry& entry, const std::vector<OutputLatencyChange>& changes);
    void onCanvasTap(const Hit& hit);
    void perform(const std::string& id, NodeId node);
    void connectRequest(const ConnectRequest& request);
    void applyZoom();
    void placeBubble(const juce::Rectangle<int>& anchor);
    bool selectNewPlugin();
    bool locked() const noexcept
    {
        return showMode_;
    }

    IRackSource& source_;
    std::unordered_map<std::uint32_t, std::pair<std::string, bool>>
        editorCache_; ///< WS-155: plugin -> (clave, hasEditor)
    ChannelId channel_;
    ChainState state_;
    bool showMode_ = false;
    bool resultExplained_ = false; ///< ver `resultExplained()`
    NodeId selectedNode_;
    int selectedEdge_ = -1;
    ConnectDraft draft_;
    int zoomLevel_ = 0;
    double overviewZoom_ = 0.0; ///< > 0 = vista general con ese factor
    bool awaitingPlugin_ = false;
    bool pluginArmed_ = false;          ///< la biblioteca ya devolvió el control con un plugin elegido
    std::vector<NodeId> pluginsBefore_; ///< plugins del lienzo al pedir la biblioteca

    IconButton close_;
    IconButton prev_;
    IconButton next_;
    IconButton toLinear_;
    IconButton zoomOut_;
    IconButton zoomIn_;
    IconButton thumbs_; // WS-210: «Miniaturas»
    IconButton addPlugin_;
    IconButton fit_;
    IconButton help_; // WS-124
    juce::String removeLabel_{
        tr("app.chain.bar.removeBus")}; ///< WS-142: rótulo de «Quitar», que se omite si falta ancho
    IconButton removeChannel_;          // WS-090: el texto cambia a "Quitar canal" según el canal
    ChannelId afterRemoval_;            ///< WS-090: canal al que pasa la vista cuando llegue la baja del motor
    /// WS-210: el lienzo avisa al desplazarse para pedir las miniaturas de los nodos que entran en pantalla.
    class ChainViewport : public juce::Viewport
    {
    public:
        std::function<void()> onScrolled;
        void visibleAreaChanged(const juce::Rectangle<int>&) override
        {
            if (onScrolled)
                onScrolled();
        }
    };
    ChainViewport viewport_;
    ChainCanvas canvas_;
    ChainSidePanel side_;
    ChainOutputColumn column_;         ///< WS-163 (b)
    TextEntryPanel levelEntry_;        ///< WS-163 (b): teclear un nivel
    ChannelId levelEntryBus_;          ///< WS-163 (b): de qué fila (sin valor = el fader del canal)
    ChannelId levelEntryEmitter_;      ///< WS-163 (c): quién manda el envío de esa fila
    ChainReceivesPanel receives_;      ///< WS-163 (c): «Recibe de»
    void refreshStageGains();          ///< WS-214: línea de sólo lectura de la Entrada
    void applyInputGain(float db);     ///< WS-214
    void openGainEntry();              ///< WS-214: teclear la ganancia de entrada
    std::size_t revealRowsBefore_ = 0; ///< WS-163 (c): filas al pedir «+ Bus de efecto» (0 = nada que enseñar)
    bool revealNewBus_ = false;
    ChainWidthSplit split_; ///< WS-163 (b): reparto vigente del ancho (lienzo, panel y columna)
    ChainChoicePanel overlay_;
    ChainHelpSheet helpSheet_; // WS-124
    bool helpSheetOpen_ = false;
    bool bubbleVisible_ = false; // WS-124: globo de ayuda de la pulsación larga
    juce::String bubbleTitle_, bubbleText_;
    juce::Rectangle<int> bubbleRect_;
    juce::uint32 bubbleSince_ = 0;
    std::function<void(const std::string&)> overlayPick_;
    bool overlayOpen_ = false;
    bool routeLatencyWarning_ = false; ///< WS-166 (b): el panel abierto es el aviso de latencia de «Va a»
    juce::String titleText_, zoomText_;
    LabelValueText infoLine_; ///< WS-308: la línea de estado por piezas (rótulo, valor y aclaración)
    juce::Rectangle<int> titleArea_, zoomArea_, infoArea_, topBand_, toolBand_, statusArea_;
    ThumbnailCache thumbCache_;       ///< WS-080
    ThumbnailRequests thumbRequests_; ///< WS-080
    bool showThumbnails_ = true;
    bool chainThumbs_ = false; ///< WS-210: botón «Miniaturas» encendido
    bool panelHeldBack_ =
        false; ///< WS-210: el panel lateral se retira mientras está abierto el menú «...» del mismo nodo
    bool syncingThumbs_ = false; ///< WS-210: evita reentradas (el mock avisa de forma síncrona)
    double pinchAccum_ = 1.0;
    juce::uint32 pinchLast_ = 0;
    int meterTicks_ = 0;
    BudgetBar budget_;                ///< WS-048 (b): latencia del canal frente al presupuesto (None = sin presupuesto)
    juce::Rectangle<int> budgetArea_; ///< vacío si no hay presupuesto o no cabe
};
} // namespace backlinedsp::ui
