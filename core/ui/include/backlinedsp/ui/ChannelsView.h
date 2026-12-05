#pragma once

// WS-114 (c), ADR-0012: modo Canales. Dos subpestañas:
//  - «Canales»: lista de canales y buses a la izquierda (número, nombre, patch, mute/solo y un medidor fino de la
//    salida: es el selector de canal con medidores) y, a la derecha, la ficha del seleccionado: nombre, color, trim,
//    mute/solo, entrada y salida (el patch de la pantalla I/O, por canal), envíos, orden (atenuado hasta
//    `channel.move`, WS-135) y quitar. «Añadir canal» y «Añadir bus» respetan los límites de la edición.
//  - «Dispositivo»: la antigua pantalla I/O (`IoView`, embebida): tipo, dispositivo, tasa, buffer, latencia, loopback,
//    presupuesto de latencia, matriz de patch y diagnóstico.
// Sólo habla con IRackSource. Las decisiones están en rack/ChannelsLogic.h. Con el modo SHOW se ve todo; patch,
// dispositivo y estructura quedan bloqueados; nombre, color, trim, mute y solo siguen operativos.

#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/SelectButton.h"
#include "backlinedsp/ui/TextEntryPanel.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Una fila de la lista de canales: marca de color, número y nombre, resumen del patch, marcas M/S y un medidor fino.
class ChannelsRowView : public WsComponent
{
public:
    ChannelsRowView();

    void setRow(const ChannelsRow& row, bool selected);
    void setLevel(float peakDb);
    [[nodiscard]] const ChannelsRow& row() const noexcept
    {
        return row_;
    }
    [[nodiscard]] ChannelId channelId() const noexcept
    {
        return row_.id;
    }
    [[nodiscard]] bool isSelected() const noexcept
    {
        return selected_;
    }
    [[nodiscard]] float level() const noexcept
    {
        return peakDb_;
    }
    /// Alto de una fila con la densidad actual (nunca menos que un objetivo táctil).
    [[nodiscard]] static int preferredHeight(Density density);
    /// Lo que hace un toque; también lo usan las acciones de captura y las pruebas.
    void activate();

    std::function<void(ChannelId)> onSelect;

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
    ChannelsRow row_;
    bool selected_ = false;
    float peakDb_ = kMinDb;
};

/// Muestra de color de la ficha: un cuadrado con el color (dato de sesión) y un aro si es el elegido.
class ColourSwatch : public WsComponent
{
public:
    ColourSwatch();

    void setColour(std::uint32_t argb);
    void setChosen(bool chosen);
    [[nodiscard]] std::uint32_t colour() const noexcept
    {
        return argb_;
    }
    [[nodiscard]] bool isChosen() const noexcept
    {
        return chosen_;
    }
    void activate();

    std::function<void(std::uint32_t)> onChoose;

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
    std::uint32_t argb_ = 0;
    bool chosen_ = false;
};

/// WS-144: dibujo fuera de pantalla del menú de patch (columnas que caben en `maxHeight`, como las reparte JUCE), con
/// el mismo estilo que el menú real. Sólo para capturas y pruebas; no abre ninguna ventana.
class PatchMenuPreview : public juce::Component
{
public:
    PatchMenuPreview(juce::LookAndFeel& laf, std::vector<PatchOption> options, int minColumnWidth, int maxHeight);
    void paint(juce::Graphics&) override;
    [[nodiscard]] int columns() const noexcept
    {
        return columns_;
    }

private:
    std::vector<PatchOption> options_;
    int itemHeight_ = 0;
    int columnWidth_ = 0;
    int perColumn_ = 0;
    int columns_ = 1;
};

class ChannelsView : public WsComponent
{
public:
    ChannelsView(IRackSource& source, std::shared_ptr<DeviceScanner> scanner);
    ~ChannelsView() override;

    /// Relee el estado de la fuente (lista, ficha, bloqueo del modo SHOW) y, si se ve, el de Dispositivo.
    void refresh();
    /// Cada ~33 ms desde RackView con el modo a la vista: medidores de la lista.
    void tick(juce::uint32 nowMs);

    // ---- Subpestañas
    void setTab(ChannelsTab tab);
    [[nodiscard]] ChannelsTab tab() const noexcept
    {
        return tab_;
    }
    [[nodiscard]] WsButton& tabButton(ChannelsTab tab) noexcept
    {
        return tab == ChannelsTab::Channels ? tabChannels_ : tabDevice_;
    }
    /// La subpestaña Dispositivo (la antigua pantalla I/O). Se crea al pedirla por primera vez.
    [[nodiscard]] IoView* deviceView() noexcept
    {
        return device_.get();
    }
    /// Crea la vista de Dispositivo si aún no existe (sin mostrarla).
    IoView& ensureDevice();
    [[nodiscard]] bool deviceShown() const noexcept
    {
        return device_ != nullptr && device_->isVisible();
    }

    // ---- Consulta (pruebas y capturas)
    [[nodiscard]] int rowCount() const noexcept
    {
        return static_cast<int>(rowViews_.size());
    }
    [[nodiscard]] ChannelsRowView* rowView(int index);
    [[nodiscard]] ChannelsRowView* rowViewById(ChannelId id);
    [[nodiscard]] ChannelId selected() const noexcept
    {
        return selected_;
    }
    [[nodiscard]] const ChannelsRights& rights() const noexcept
    {
        return rights_;
    }
    [[nodiscard]] bool showLocked() const noexcept
    {
        return showMode_;
    }
    [[nodiscard]] const juce::String& cardTitle() const noexcept
    {
        return cardTitle_;
    }
    [[nodiscard]] const MovePlan& movePlan() const noexcept
    {
        return movePlan_;
    }
    [[nodiscard]] const AddPlan& addPlan(bool bus) const noexcept
    {
        return bus ? addBusPlan_ : addChannelPlan_;
    }
    [[nodiscard]] const std::vector<PatchOption>& inputOptions() const noexcept
    {
        return inputOptions_;
    }
    [[nodiscard]] const std::vector<PatchOption>& outputOptions() const noexcept
    {
        return outputOptions_;
    }
    /// WS-166 (a): las opciones de «Va a» del selector de Salida: las de `outputOptions()` (mismo orden) y, tras ellas,
    /// los grupos y «+ Nuevo grupo…» (`goesToEntries`, la misma función que la columna de la Cadena y el pie del Rack).
    [[nodiscard]] const std::vector<RouteEntry>& goesToOptions() const noexcept
    {
        return goesTo_;
    }
    [[nodiscard]] WsButton& renameButton() noexcept
    {
        return rename_;
    }
    [[nodiscard]] ColourSwatch& swatch(int index)
    {
        return *swatches_[static_cast<std::size_t>(index)];
    }
    [[nodiscard]] ColourSwatch& customSwatch() noexcept
    {
        return customSwatch_;
    }
    [[nodiscard]] WsButton& customColourButton() noexcept
    {
        return customColour_;
    }
    [[nodiscard]] WsButton& trimDownButton() noexcept
    {
        return trimDown_;
    }
    [[nodiscard]] WsButton& trimUpButton() noexcept
    {
        return trimUp_;
    }
    [[nodiscard]] WsButton& trimResetButton() noexcept
    {
        return trimReset_;
    }
    [[nodiscard]] WsButton& muteButton() noexcept
    {
        return mute_;
    }
    [[nodiscard]] WsButton& soloButton() noexcept
    {
        return solo_;
    }
    /// Los selectores de patch de la ficha (Entrada y Salida).
    [[nodiscard]] SelectButton& inputSelect() noexcept
    {
        return inputSelect_;
    }
    [[nodiscard]] SelectButton& outputSelect() noexcept
    {
        return outputSelect_;
    }
    /// Dibujo fuera de pantalla del menú de un lado (capturas y pruebas); nullptr si no hay opciones que ofrecer.
    [[nodiscard]] std::unique_ptr<PatchMenuPreview> patchMenuPreview(bool input, int maxHeight) const;
    [[nodiscard]] WsButton& openChainButton() noexcept
    {
        return openChain_;
    }
    [[nodiscard]] WsButton& moveUpButton() noexcept
    {
        return moveUp_;
    }
    [[nodiscard]] WsButton& moveDownButton() noexcept
    {
        return moveDown_;
    }
    [[nodiscard]] WsButton& removeButton() noexcept
    {
        return remove_;
    }
    [[nodiscard]] WsButton& addChannelButton() noexcept
    {
        return addChannel_;
    }
    [[nodiscard]] WsButton& addBusButton() noexcept
    {
        return addBus_;
    }
    [[nodiscard]] TextEntryPanel& entryPanel() noexcept
    {
        return entry_;
    }
    [[nodiscard]] ChainChoicePanel& confirmPanel() noexcept
    {
        return confirm_;
    }
    [[nodiscard]] bool confirmOpen() const noexcept
    {
        return confirmOpen_;
    }
    [[nodiscard]] bool entryOpen() const noexcept
    {
        return entry_.isOpen();
    }
    /// Alto del contenido de la ficha y de la lista (para comprobar que hay scroll en Táctil).
    [[nodiscard]] int cardContentHeight() const
    {
        return card_.getHeight();
    }
    [[nodiscard]] int listContentHeight() const
    {
        return listContent_.getHeight();
    }
    [[nodiscard]] int cardContentWidth() const
    {
        return card_.getWidth();
    }
    [[nodiscard]] int cardViewportHeight() const
    {
        return cardViewport_.getHeight();
    }
    [[nodiscard]] int cardViewY() const
    {
        return cardViewport_.getViewPositionY();
    }
    [[nodiscard]] int listAreaRight() const
    {
        return listViewport_.getRight();
    }
    [[nodiscard]] int cardAreaLeft() const
    {
        return cardViewport_.getX();
    }
    void scrollCardTo(int y)
    {
        cardViewport_.setViewPosition(0, y);
    }

    // ---- Acciones (las llaman los botones, las acciones de captura y las pruebas)
    void selectChannel(ChannelId id);
    /// Renombra al seleccionado. false si el nombre no vale (se avisa) o no cambia.
    bool rename(const std::string& name);
    void openRename();
    void setColour(std::uint32_t argb);
    void openCustomColour();
    void stepTrim(int steps);
    void resetTrim();
    void toggleMute();
    void toggleSolo();
    void togglePort(bool input, int physical);
    /// WS-144: abre el menú de patch del lado (por el `menuRunner` del selector, o un `PopupMenu` asíncrono). Con SHOW
    /// activo no se abre: se avisa del bloqueo.
    void openPatchMenu(bool input);
    /// Lo que hace elegir la opción `optionIndex` del menú (la 0 es «Sin entrada»/«Sin salida»). false si no existe.
    bool choosePatchOption(bool input, int optionIndex);
    /// WS-166 (a): «+ Nuevo grupo…» del selector de Salida: pide el nombre (propone «Grupo N») y crea el grupo con el
    /// canal seleccionado dentro en UNA orden.
    void openNewGroup();
    /// Deja el patch del lado exactamente en `ports` (ver `opsToSetPatch`).
    void setPatch(bool input, const std::vector<int>& ports);
    void move(int delta);
    void addChannel(bool bus);
    /// WS-166 (b): si aplicar `entry` al canal seleccionado cambia la latencia de un grupo de salidas, abre el aviso
    /// («la salida 1-2 pasará de 5,5 a 8,2 ms») con Cancelar y Cambiar (que ejecuta `apply`) y devuelve true; si no
    /// cambia nada devuelve false y no hace nada.
    bool askRouteLatency(const RouteEntry& entry, std::function<void()> apply);
    /// «Quitar»: abre la confirmación (o explica por qué no se puede).
    void requestRemove();
    /// Responde al panel de confirmación abierto por `requestRemove` (lo que harían sus botones).
    bool confirmRemove(bool remove);
    void closeEntry();

    std::function<void(CommandResult, const juce::String&)> onResult; ///< resultado + texto si fue Ok
    std::function<void(const juce::String&, NoticeClass)>
        onStatus; ///< texto para el usuario CON SU CLASE (WS-253 a: confirmación / motivo / pista / suceso)
    std::function<void(ChannelId)> onOpenChain; ///< «Editar envíos en la Cadena»
    std::function<void()> onSaveDiagnosticsAs;  ///< «Guardar como…» del informe (Dispositivo)

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    enum class LabelKind
    {
        Heading,
        Caption,
        Value,
        Mono,
        Info,
        Warning,
        Title ///< WS-180 (e): título de la ficha (nombre de usuario: nunca en mayúsculas)
    };
    struct Label
    {
        juce::Rectangle<int> area;
        juce::String text;
        LabelKind kind = LabelKind::Value;
    };
    class CardContent : public juce::Component
    {
    public:
        explicit CardContent(const ChannelsView& owner) : owner_(owner)
        {
        }
        void paint(juce::Graphics& g) override
        {
            owner_.paintCard(g);
        }

    private:
        const ChannelsView& owner_;
    };
    class ListContent : public juce::Component
    {
    public:
        void paint(juce::Graphics&) override
        {
        }
    };

    void report(CommandResult result, const juce::String& okText = {});
    void runOps(const std::vector<ChannelOp>& ops);
    /// WS-148: el motor rechazó más tarde una orden de patch: se avisa y se vuelve a dibujar el patch publicado.
    void patchRejected(const PatchRejection& rejection);
    void rebuildRows();
    void rebuildCard();
    void layoutList();
    void layoutCard();
    void applyVisibility();
    void paintCard(juce::Graphics& g) const;
    void say(const juce::String& text, NoticeClass cls);
    void openEntry(const TextEntryPanel::Config& config, std::function<juce::String(const juce::String&)> submit);
    void closeConfirm();
    [[nodiscard]] const ChannelView* selectedView() const;
    [[nodiscard]] int selectedIndex() const;
    [[nodiscard]] bool deviceAvailable() const noexcept
    {
        return device_ != nullptr;
    }

    IRackSource& source_;
    std::shared_ptr<DeviceScanner> scanner_;
    ChannelsTab tab_ = ChannelsTab::Channels;
    bool showMode_ = false;
    ChannelsRights rights_;
    ChannelId selected_;
    int selectedAt_ = 0;
    // Toques seguidos en el trim: el estado del motor tarda en volver, así que cada toque parte del valor pedido antes
    ChannelId trimPendingFor_;
    float trimPending_ = 0.0f;
    juce::uint32 trimPendingAt_ = 0;
    int pendingNewFrom_ = -1; ///< tras «Añadir»: nº de canales antes; al crecer se selecciona el último

    // Datos que muestra la ficha (calculados en rebuildCard)
    juce::String cardTitle_, headerCount_;
    MovePlan movePlan_;
    AddPlan addChannelPlan_, addBusPlan_;
    std::vector<PatchOption> inputOptions_, outputOptions_;
    std::vector<RouteEntry> goesTo_; ///< WS-166 (a): `goesToEntries` del canal seleccionado
    RemovePlan removePlan_;
    ChannelsRow cardRow_;
    bool hasCard_ = false;

    WsButton tabChannels_;
    WsButton tabDevice_;
    juce::Viewport listViewport_;
    ListContent listContent_;
    std::vector<std::unique_ptr<ChannelsRowView>> rowViews_;
    WsButton addChannel_;
    WsButton addBus_;
    juce::Viewport cardViewport_;
    CardContent card_{*this};
    WsButton rename_;
    std::vector<std::unique_ptr<ColourSwatch>> swatches_;
    ColourSwatch customSwatch_;
    WsButton customColour_;
    WsButton trimDown_, trimUp_, trimReset_;
    WsButton mute_, solo_;
    SelectButton inputSelect_, outputSelect_;
    WsButton openChain_;
    WsButton moveUp_, moveDown_;
    WsButton remove_;
    std::vector<Label> labels_;
    std::unique_ptr<IoView> device_;
    TextEntryPanel entry_;
    ChainChoicePanel confirm_;
    bool confirmOpen_ = false;
    ChannelId confirmFor_;
    std::function<void()> pendingRouteApply_; ///< WS-166 (b): lo que hace «Cambiar» en el aviso de latencia de «Va a»

    juce::Rectangle<int> headerArea_, bannerArea_, addInfoArea_, listArea_;
    juce::String bannerText_, addInfoText_;
};
} // namespace backlinedsp::ui
