#pragma once

// WS-114 (d), ADR-0012: modo Mapping. Una tabla única de lo que dispara cosas: el Program Change y la tecla de cada
// snapshot, el Pánico, los bindings del control externo (CC o nota hacia parámetro, bypass y mute, paso de snapshot) y
// las direcciones OSC. Cabecera con el estado del dispositivo MIDI y el último mensaje recibido, filtro por texto,
// fuente y canal, y los botones Aprender, Quitar y Rango de cada fila. Sólo habla con IRackSource; las decisiones están
// en rack/MappingLogic.h. Con el modo SHOW la tabla se ve y no se edita.

#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/SelectButton.h"
#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/MappingLogic.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
class MappingAddPanel;
class MappingRangePanel;

/// Una fila de la tabla. Pinta las columnas que reparte `planMappingColumns` y lleva sus botones.
class MappingRowView : public WsComponent
{
public:
    MappingRowView();

    /// `editable` = se puede aprender, quitar y editar; `keyCapture` = hay teclado físico (la tecla no se captura en
    /// Táctil).
    void setRow(const MappingRow& row, bool editable, bool keyCapture);
    [[nodiscard]] const MappingRow& row() const noexcept
    {
        return row_;
    }
    [[nodiscard]] WsButton& learnButton() noexcept
    {
        return learn_;
    }
    [[nodiscard]] WsButton& removeButton() noexcept
    {
        return remove_;
    }
    [[nodiscard]] WsButton& rangeButton() noexcept
    {
        return range_;
    }
    [[nodiscard]] const MappingColumns& columns() const noexcept
    {
        return columns_;
    }
    /// Alto de una fila con la densidad actual.
    [[nodiscard]] static int preferredHeight(Density density);

    std::function<void(const MappingRow&)> onLearn;  ///< «Aprender», «Asignar» o «Cancelar»
    std::function<void(const MappingRow&)> onRemove; ///< «Quitar»
    std::function<void(const MappingRow&)> onRange;  ///< «Rango»

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    void updateTexts();

    MappingRow row_;
    bool editable_ = true;
    bool keyCapture_ = true;
    MappingColumns columns_;
    WsButton learn_;
    WsButton remove_{tr("app.mapping.row.remove")};
    WsButton range_{tr("app.mapping.row.range")};
};

class MappingView : public WsComponent
{
public:
    /// WS-144: dónde empieza la tabla (y de la primera fila dentro de la vista) y cuántas filas enteras caben.
    [[nodiscard]] int tableTop() const noexcept
    {
        return viewport_.getY();
    }
    [[nodiscard]] int visibleRowCount() const
    {
        return viewport_.getHeight() / std::max(1, MappingRowView::preferredHeight(density()));
    }
    explicit MappingView(IRackSource& source);
    ~MappingView() override;

    /// Relee el estado de la fuente (filas, cabecera, bloqueo del modo SHOW). Barata si nada cambió.
    void refresh();
    /// Cada ~33 ms desde RackView: avanza el seguimiento del aprendizaje y los medidores del selector de canal.
    void tick(juce::uint32 nowMs);

    // ---- Consulta (pruebas y capturas)
    [[nodiscard]] int rowCount() const noexcept
    {
        return static_cast<int>(rowViews_.size());
    }
    [[nodiscard]] MappingRowView* rowView(int index);
    [[nodiscard]] MappingRowView* rowViewById(const std::string& id);
    [[nodiscard]] const std::vector<MappingRow>& allRows() const noexcept
    {
        return allRows_;
    }
    [[nodiscard]] const std::vector<MappingRow>& shownRows() const noexcept
    {
        return shown_;
    }
    [[nodiscard]] const MappingHeader& header() const noexcept
    {
        return header_;
    }
    [[nodiscard]] const MappingFilter& filter() const noexcept
    {
        return filter_;
    }
    [[nodiscard]] bool editable() const noexcept
    {
        return editable_;
    }
    [[nodiscard]] juce::String lockText() const;
    [[nodiscard]] juce::String countText() const;
    /// «●  », «▲  » o «○  » según el estado del dispositivo MIDI.
    [[nodiscard]] juce::String indicatorMark() const;
    [[nodiscard]] juce::String emptyText() const;
    [[nodiscard]] const std::string& learningRow() const noexcept
    {
        return learn_.target();
    }
    [[nodiscard]] const std::string& capturingRow() const noexcept
    {
        return capturingRow_;
    }

    // ---- Filtro
    void setFilterText(const juce::String& text);
    void setSourceFilter(std::optional<MapSource> source);
    void setChannelFilter(std::optional<ChannelId> channel);
    void setShowUnassigned(bool show);
    [[nodiscard]] juce::TextEditor& filterEditor() noexcept
    {
        return filterEditor_;
    }
    [[nodiscard]] WsButton& sourceChip(MapSource source) noexcept
    {
        return *chips_[static_cast<std::size_t>(source)];
    }
    [[nodiscard]] WsButton& allSourcesChip() noexcept
    {
        return allSources_;
    }
    [[nodiscard]] WsButton& unassignedToggle() noexcept
    {
        return unassigned_;
    }
    [[nodiscard]] WsButton& settingsLink() noexcept
    {
        return settingsLink_;
    }
    /// WS-144: el filtro de canal («Canal: Todos ▾») y, si los chips de fuente no caben, el de fuente.
    [[nodiscard]] SelectButton& channelSelect() noexcept
    {
        return channelSelect_;
    }
    [[nodiscard]] SelectButton& sourceSelect() noexcept
    {
        return sourceSelect_;
    }
    [[nodiscard]] bool sourceChipsShown() const noexcept
    {
        return sourceChipsShown_;
    }

    // ---- Acciones de una fila (las llaman los botones, las acciones de captura y las pruebas)
    /// Aprender (o cancelar el aprendizaje de esa fila). Una fila de tecla entra en la captura de tecla.
    void learn(const MappingRow& row);
    void remove(const MappingRow& row);

    // ---- Captura de la tecla de un snapshot (la misma regla que en Cues, sin duplicarla: `stepKeyCapture`)
    void beginKeyCapture(const MappingRow& row);
    void cancelKeyCapture();
    /// Procesa una pulsación en captura: Esc cancela, Retroceso quita, una reservada se rechaza con motivo, una
    /// repetida pide confirmación y el resto se asigna. false si no se está capturando.
    bool handleCaptureKey(const KeyChord& chord);
    void confirmKeyReassign();
    void cancelKeyReassign();
    [[nodiscard]] bool isCapturingKey() const noexcept
    {
        return !capturingRow_.empty();
    }
    [[nodiscard]] bool hasKeyConflict() const noexcept
    {
        return conflict_.has_value();
    }
    [[nodiscard]] juce::String keyMessage() const;
    [[nodiscard]] bool keyCaptureAvailable() const noexcept;
    [[nodiscard]] WsButton& reassignButton() noexcept
    {
        return reassign_;
    }
    [[nodiscard]] WsButton& reassignCancelButton() noexcept
    {
        return reassignCancel_;
    }

    // ---- Añadir asignación y editar el rango (etapa d2)
    [[nodiscard]] WsButton& addButton() noexcept
    {
        return addButton_;
    }
    [[nodiscard]] WsButton& cancelLearnButton() noexcept
    {
        return cancelLearn_;
    }
    /// Abre el panel «Añadir asignación» (con el canal del selector ya elegido, si lo hay). Con SHOW responde Locked.
    void openAdd();
    void closeAdd();
    [[nodiscard]] bool addOpen() const noexcept;
    [[nodiscard]] MappingAddPanel* addPanel() noexcept
    {
        return addPanel_.get();
    }
    /// Abre el editor del rango de una fila de parámetro. Con SHOW responde Locked.
    void openRange(const MappingRow& row);
    void closeRange();
    [[nodiscard]] bool rangeOpen() const noexcept;
    [[nodiscard]] MappingRangePanel* rangePanel() noexcept
    {
        return rangePanel_.get();
    }
    /// Nombre del parámetro para el objetivo de una fila (de `pluginDetail`).
    [[nodiscard]] std::string paramName(const ParamAddress& address) const;

    std::function<void(CommandResult, const juce::String&)> onResult; ///< resultado + texto si fue Ok
    std::function<void(const juce::String&, NoticeClass)>
        onStatus; ///< texto para el usuario CON SU CLASE (WS-253 a: confirmación / motivo / pista / suceso)
    std::function<void()> onOpenSettings; ///< «Ajustes › MIDI»

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusLost(FocusChangeType) override;

protected:
    void styleChanged() override;

private:
    class RowsContent : public juce::Component
    {
    public:
        void paint(juce::Graphics&) override
        {
        }
    };

    void report(CommandResult result, const juce::String& okText = {});
    void runOps(const std::vector<MappingOp>& ops, const juce::String& okText);
    void rebuildRows(bool force);
    void updateChannelSelect();
    void layoutRows();
    [[nodiscard]] int rowsWidth() const;
    void updateFilterButtons();
    void endCapture();
    void applyFilter();
    void refreshHeader();
    void armReveal(juce::uint32 windowMs);
    void revealIfNew();
    void styleOverlays();

    IRackSource& source_;
    bool linked_ = true;
    bool editable_ = true;
    bool showMode_ = false;

    MappingHeader header_;
    MappingFilter filter_;
    MidiActivityTracker activity_;
    MappingLearnTracker learn_;
    std::vector<MappingRow> allRows_, shown_;
    std::string signature_;

    std::string capturingRow_;
    juce::String keyReason_;
    std::optional<KeyAssessment> conflict_;
    KeyChord conflictChord_;
    SnapshotId conflictFor_;

    TextField filterEditor_;
    WsButton allSources_{tr("app.mapping.source.all")};
    std::vector<std::unique_ptr<WsButton>> chips_;
    WsButton unassigned_{tr("app.mapping.filter.unassigned")};
    WsButton settingsLink_;
    WsButton addButton_; // el texto lleva tilde: se pone con fromUTF8 en el constructor
    WsButton cancelLearn_;
    WsButton reassign_{tr("app.mapping.reassign")};
    WsButton reassignCancel_{tr("app.mapping.reassignCancel")};
    SelectButton channelSelect_;
    SelectButton sourceSelect_;
    bool sourceChipsShown_ = true;
    std::unique_ptr<MappingAddPanel> addPanel_;
    std::unique_ptr<MappingRangePanel> rangePanel_;
    bool revealNew_ = false; ///< tras añadir o aprender, desplaza la tabla hasta el binding nuevo
    juce::uint32 revealUntilMs_ = 0;
    std::vector<std::uint32_t> knownBindings_;
    juce::Viewport viewport_;
    RowsContent content_;
    std::vector<std::unique_ptr<MappingRowView>> rowViews_;

    juce::Rectangle<int> titleArea_, statusArea_, lineArea_, columnsArea_, channelsArea_, emptyArea_;
    MappingColumns headerColumns_;
    int rowsLeft_ = 0;
    bool statusInline_ = false; ///< WS-144: el estado MIDI va en la fila del título (si no cabe, en su propia línea)
};
} // namespace backlinedsp::ui
