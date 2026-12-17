#pragma once

#include "backlinedsp/ui/StateToggle.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace backlinedsp::ui
{
// Un slot de plugin: [B bypass] nombre + formato + latencia [⋯ menu]. Toque = abrir; pulsación larga (500 ms) o "⋯" =
// menú; arrastrar = mover/copiar. Nada depende de hover ni de clic derecho (el clic derecho es un atajo más).
class SlotComponent : public WsComponent, private juce::Timer
{
public:
    static constexpr int longPressMs = 500;
    static constexpr int dragThresholdPx = 8;

    SlotComponent();

    void setView(const SlotView& view, int index, int count);
    const SlotView& view() const noexcept
    {
        return view_;
    }
    int index() const noexcept
    {
        return index_;
    }

    std::function<void(PluginId, bool)> onBypass;
    std::function<void(SlotComponent&)> onMenuRequested;
    std::function<void(PluginId)> onOpen;
    std::function<void(SlotComponent&, const juce::MouseEvent&)> onDragStarted;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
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
    void styleChanged() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    void timerCallback() override;

    SlotView view_;
    int index_ = 0;
    int count_ = 0;
    bool pressed_ = false;
    bool gestureConsumed_ = false; // pulsación larga o arrastre ya disparados
    StateToggle bypass_{tr("app.rack.mark.bypass"), ControlState::Bypass, tr("app.chain.bypass")};
    WsButton more_;
};

// Ids del menú de un slot.
enum SlotMenuId : int
{
    kMenuOpen = 1,
    kMenuBypass,
    kMenuUp,
    kMenuDown,
    kMenuReplace,
    kMenuRemove,
    kMenuKeyFrom,            // WS-204: «Key desde…» (sólo en plugins que admiten key)
    kMenuMoveToChannel = 90, // submenús (sin acción propia)
    kMenuCopyToChannel = 91,
    kMenuMoveBase = 100,
    kMenuCopyBase = 200
};

struct SlotMenuEntry
{
    int id = 0;
    juce::String text;
    bool separator = false;
    bool submenu = false;
    bool dimmed = false; ///< bloqueado por el modo SHOW: se ve atenuado pero se puede tocar y explica el bloqueo
};

/// Entradas del menú de un slot. Con `locked` (modo SHOW) las acciones de routing y carga siguen ahí, atenuadas y con
/// "(bloqueado)": al tocarlas el motor responde "Bloqueado por modo show".
/// WS-204: con `admitsKey` (el plugin tiene bus de sidechain) añade «Key desde…» antes del separador de «Quitar».
std::vector<SlotMenuEntry> slotMenuEntries(bool bypass, bool locked, bool admitsKey = false);

/// Dibuja las entradas con el LookAndFeel del menú emergente, para las capturas (los menús reales viven en ventanas
/// propias que `createComponentSnapshot` no incluye).
class SlotMenuPreview : public juce::Component
{
public:
    SlotMenuPreview(std::vector<SlotMenuEntry> entries, int width);
    void paint(juce::Graphics&) override;

private:
    std::vector<SlotMenuEntry> entries_;
    std::vector<int> heights_;
};

// Lista vertical de slots con arrastrar/soltar y reordenar, más la fila "(+)". Reutilizable por la vista Cadena
// (WS-044).
class ChainStrip : public WsComponent, public juce::DragAndDropTarget
{
public:
    ChainStrip();

    /// Datos de la cadena. Sólo toca los hijos si algo cambió.
    void setSlots(ChannelId channel, const std::vector<SlotView>& slots, bool channelActive);
    /// Canales a los que se puede mover/copiar desde el menú (excluye el propio).
    void setTargets(std::vector<std::pair<ChannelId, juce::String>> targets);
    /// Bloqueado (modo SHOW o canal grafo): no admite soltar ni añadir. `reason` es el texto que se muestra al
    /// intentarlo; vacío = "Bloqueado por modo show".
    void setLocked(bool locked, const std::string& reason = {});
    /// Envíos del canal (WS-044), en filas de sólo lectura bajo la fila "(+)". Tocar una abre la vista Cadena.
    void setSends(const std::vector<SendLine>& sends);

    int preferredHeight() const;
    /// Rectángulo del slot en coordenadas de la cadena (vacío si no existe).
    juce::Rectangle<int> slotBounds(PluginId plugin) const;
    /// Vista previa del menú de ese slot (nullptr si no existe), para capturas.
    std::unique_ptr<SlotMenuPreview> makeMenuPreview(PluginId plugin, int width) const;
    ChannelId channel() const noexcept
    {
        return channel_;
    }

    std::function<void(PluginId, bool)> onBypass;
    std::function<void(PluginId, SlotChoice)> onChoice;
    /// Soltar un slot: id, canal de origen, hueco destino, ¿copiar?
    std::function<void(PluginId, ChannelId, int, bool)> onDrop;
    std::function<void()> onAddRequested;
    std::function<void()> onSendTapped; ///< WS-044: se tocó una fila de envío
    std::function<void(const std::string&, NoticeClass)> onStatus;

    void resized() override;
    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;

    // DragAndDropTarget
    bool isInterestedInDragSource(const SourceDetails&) override;
    void itemDragEnter(const SourceDetails&) override;
    void itemDragMove(const SourceDetails&) override;
    void itemDragExit(const SourceDetails&) override;
    void itemDropped(const SourceDetails&) override;

    static juce::var dragDescription(PluginId plugin, ChannelId from);

protected:
    void styleChanged() override;

private:
    int rowHeight() const
    {
        return controlHeight(density());
    }
    int rowPitch() const
    {
        return rowHeight() + metricsFor(density()).gap;
    }
    void showMenu(SlotComponent& slot);
    void beginDrag(SlotComponent& slot, const juce::MouseEvent& e);
    bool parseDescription(const SourceDetails& details, PluginId& plugin, ChannelId& from) const;

    std::string lockMessage() const;

    ChannelId channel_;
    std::vector<SlotView> slots_;
    std::vector<SendLine> sends_;
    bool channelActive_ = true;
    bool locked_ = false;
    std::string lockReason_;
    int dropGap_ = -1;
    std::vector<std::unique_ptr<SlotComponent>> slotComponents_;
    WsButton add_;
    std::vector<std::pair<ChannelId, juce::String>> targets_;
};
} // namespace backlinedsp::ui
