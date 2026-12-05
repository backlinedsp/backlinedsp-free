#pragma once

// WS-114 (d), etapa d2: los dos paneles del modo Mapping. Son capas propias dentro de la vista (no ventanas): el flujo
// «Añadir asignación» (acción, objetivo, origen) y el editor del rango de un parámetro (`min`, `max`, `inverted`).

#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/MappingLogic.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
class NumberStepper;

/// Editor del rango de un binding de parámetro: de y a (en %), «invertido», Aceptar y Cancelar.
class MappingRangePanel : public WsComponent
{
public:
    MappingRangePanel();
    ~MappingRangePanel() override;

    /// Abre el editor sobre una fila de parámetro.
    void open(const MappingRow& row);
    [[nodiscard]] const MappingRow& row() const noexcept
    {
        return row_;
    }
    [[nodiscard]] int minPercent() const noexcept;
    [[nodiscard]] int maxPercent() const noexcept;
    void setMinPercent(int percent);
    void setMaxPercent(int percent);
    [[nodiscard]] bool inverted() const noexcept
    {
        return inverted_;
    }
    void setInverted(bool inverted);
    /// Texto bajo los controles: «De 0 % a 100 %, invertido» y un aviso si el rango se invierte a propósito.
    [[nodiscard]] juce::String summary() const;
    [[nodiscard]] WsButton& acceptButton() noexcept
    {
        return accept_;
    }
    [[nodiscard]] WsButton& cancelButton() noexcept
    {
        return cancel_;
    }
    [[nodiscard]] WsButton& invertedButton() noexcept
    {
        return invertedToggle_;
    }
    [[nodiscard]] juce::Rectangle<int> boxBounds() const noexcept
    {
        return box_;
    }

    std::function<void(const MappingRow&, float min, float max, bool inverted)> onAccept;
    std::function<void()> onCancel;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

protected:
    void styleChanged() override;

private:
    MappingRow row_;
    bool inverted_ = false;
    std::unique_ptr<NumberStepper> from_, to_;
    WsButton invertedToggle_;
    WsButton accept_;
    WsButton cancel_;
    juce::Rectangle<int> box_, titleArea_, summaryArea_;
};

/// Flujo «Añadir asignación»: 1) acción, 2) objetivo (canal, plugin y parámetro con búsqueda; snapshot; canal), 3)
/// origen (Aprender o escribir CC, nota o programa) y opciones. El borrador es un `MappingDraft` puro; los pasos sólo
/// lo rellenan.
/// WS-144: fila de una lista de elecciones (acciones, canales, parámetros…): el mismo botón, con el texto alineado a la
/// izquierda en lugar de centrado a todo el ancho.
class ListRowButton : public WsButton
{
public:
    using WsButton::WsButton;
    void paint(juce::Graphics&) override;
};

class MappingAddPanel : public WsComponent
{
public:
    enum class Step : std::uint8_t
    {
        Action,   ///< qué hace
        Snapshot, ///< recuperar: cuál
        Channel,  ///< canal del parámetro, del bypass o del mute
        Plugin,   ///< plugin del parámetro o del bypass
        Param,    ///< parámetro, con búsqueda
        Source    ///< origen (aprender o a mano) y rango
    };

    explicit MappingAddPanel(IRackSource& source);
    ~MappingAddPanel() override;

    /// Empieza de cero. `channel` preselecciona el canal (el del selector de la cabecera).
    void open(std::optional<ChannelId> channel = std::nullopt);
    [[nodiscard]] Step step() const noexcept
    {
        return step_;
    }
    [[nodiscard]] const MappingDraft& draft() const noexcept
    {
        return draft_;
    }
    [[nodiscard]] juce::String title() const;
    [[nodiscard]] juce::String problem() const;

    // ---- Los pasos (las llaman los botones y las pruebas)
    void chooseAction(MapAction action);
    void chooseSnapshot(SnapshotId snapshot);
    void chooseChannel(ChannelId channel);
    void choosePlugin(PluginId plugin);
    void chooseParam(ParamId param);
    void setSearch(const juce::String& text);
    void back();
    void setKind(MidiSourceKind kind);
    void setMidiChannel(int channel);
    void setNumber(int number);
    void clearNumber(); ///< vacía el número escrito
    void setRange(float min, float max, bool inverted);
    /// «Aprender»: arma el aprendizaje con el borrador. Cierra el panel si la fuente lo acepta.
    void learn();
    /// «Añadir» a mano con el origen escrito.
    void addManual();
    [[nodiscard]] int entryCount() const noexcept
    {
        return static_cast<int>(entries_.size());
    }
    /// Texto, habilitado y motivo de la entrada `index` del paso actual (acciones, snapshots, canales, plugins,
    /// parámetros).
    struct Entry
    {
        std::string id;
        std::string text;
        std::string hint;
        bool enabled = true;
        friend bool operator==(const Entry&, const Entry&) = default;
    };
    [[nodiscard]] const std::vector<Entry>& entries() const noexcept
    {
        return entries_;
    }
    [[nodiscard]] WsButton* entryButton(int index);
    /// WS-144: filas de la lista que se ven enteras a la vez (con el alto actual del panel).
    [[nodiscard]] int visibleEntryRows() const
    {
        return viewport_.getHeight() / (metricsFor(density()).controlHeight + 1);
    }
    [[nodiscard]] WsButton& backButton() noexcept
    {
        return back_;
    }
    [[nodiscard]] WsButton& cancelButton() noexcept
    {
        return cancel_;
    }
    [[nodiscard]] WsButton& learnButton() noexcept
    {
        return learnButton_;
    }
    [[nodiscard]] WsButton& addButton() noexcept
    {
        return addManual_;
    }
    [[nodiscard]] juce::TextEditor& searchEditor() noexcept
    {
        return search_;
    }
    [[nodiscard]] juce::TextEditor& numberEditor() noexcept
    {
        return number_;
    }
    [[nodiscard]] WsButton& kindButton(MidiSourceKind kind) noexcept;
    [[nodiscard]] juce::Rectangle<int> boxBounds() const noexcept
    {
        return box_;
    }

    std::function<void(CommandResult, const juce::String&)> onResult;
    std::function<void()> onClose;
    std::function<void()> onLearnStarted; ///< «Aprender» armó el aprendizaje (la vista lo sigue y enseña la fila nueva)
    std::function<void()> onAdded;        ///< «Añadir» creó la asignación (la vista enseña la fila nueva)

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
    void goTo(Step step);
    [[nodiscard]] Step nextAfterChannel() const;
    void layoutSource();

    IRackSource& source_;
    Step step_ = Step::Action;
    MappingDraft draft_;
    std::optional<ChannelId> preset_;
    juce::String searchText_;
    std::vector<Entry> entries_;
    std::vector<std::unique_ptr<WsButton>> buttons_;
    juce::Viewport viewport_;
    Rows rows_;
    WsButton back_;
    WsButton cancel_;
    TextField search_;
    // Paso «Origen»
    std::unique_ptr<NumberStepper> from_, to_, midiChannel_;
    TextField number_;
    WsButton kindCc_, kindNote_, kindPc_;
    WsButton invertedToggle_;
    WsButton learnButton_;
    WsButton addManual_;
    juce::Rectangle<int> box_, titleArea_, hintArea_, problemArea_, numberLabelArea_;
};
} // namespace backlinedsp::ui
