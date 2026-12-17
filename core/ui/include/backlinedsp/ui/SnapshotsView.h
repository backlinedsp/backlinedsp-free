#pragma once

#include "backlinedsp/ui/ConfirmButton.h"
#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace backlinedsp::ui
{
// Selector numérico táctil: [−10] [−1] valor [+1] [+10]. Sin teclado: cada pulsación mueve el valor y no da la vuelta.
class NumberStepper : public WsComponent
{
public:
    NumberStepper(juce::String caption, int minimum, int maximum, bool bigSteps);

    void setValue(int value);
    int value() const noexcept
    {
        return value_;
    }
    int idealWidth() const;
    std::function<void(int)> onChanged;

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    void step(int delta);
    void updateButtons();

    juce::String caption_;
    int min_, max_, value_;
    std::vector<std::unique_ptr<WsButton>> buttons_; ///< [-10] [-1] [+1] [+10] (los de 10 sólo si bigSteps)
    std::vector<int> deltas_;
    juce::Rectangle<int> captionArea_, valueArea_;
};

// Cuadrado de color seleccionable (paleta de snapshots). El seleccionado lleva borde grueso y una marca.
class SwatchButton : public WsComponent
{
public:
    void setSwatch(std::uint32_t argb, bool selected, const juce::String& name);
    std::function<void()> onClick;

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

private:
    std::uint32_t argb_ = 0;
    bool selected_ = false;
};

// Fila de la lista de snapshots: número grande, nombre, disparador y botón "▶" de recall.
class SnapshotRow : public WsComponent
{
public:
    SnapshotRow();

    void setData(int number, const SnapshotView& view, bool selected, bool active);
    std::function<void()> onSelect;
    std::function<void()> onRecall;

    static int preferredHeight(Density d)
    {
        return controlHeight(d) + 16;
    }

    void paint(juce::Graphics&) override;
    void resized() override;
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
    void styleChanged() override;

private:
    int number_ = 0;
    SnapshotView view_;
    bool selected_ = false, active_ = false;
    WsButton recall_;
};

// Pantalla de snapshots: lista a la izquierda, detalle a la derecha. Sólo habla con IRackSource.
class SnapshotsView : public WsComponent
{
public:
    explicit SnapshotsView(IRackSource& source);
    ~SnapshotsView() override;

    /// Relee el estado de la fuente (lista, activo, selección, bloqueo del modo SHOW).
    void refresh();

    int selectedIndex() const;
    SnapshotId selectedId() const noexcept
    {
        return selectedId_;
    }
    void select(int index);

    // Acciones: las llaman los botones, las acciones de captura (--actions) y las pruebas.
    void saveNew();
    void updateSelected();
    void recallSelected();
    void recallIndex(int index);
    void step(int delta);
    void beginRename();
    void commitRename(const juce::String& newName);
    void cancelRename();
    void setColourIndex(int index);
    void clearColour(); ///< WS-103: «Sin color»
    void setPendingChannel(int channel);
    void setPendingProgram(int program);
    void assignTrigger();
    void clearTrigger();
    void deleteSelected(); ///< lo que hace la pulsación larga de "Borrar"

    bool isRenaming() const noexcept
    {
        return renaming_;
    }
    int pendingChannel() const noexcept
    {
        return channel_.value();
    }
    int pendingProgram() const noexcept
    {
        return program_.value();
    }
    // ---- WS-103: tecla de disparo (`keyTrigger`) del snapshot seleccionado
    /// El botón «Tecla: F5» / «Sin tecla»: entra en modo captura (otra pulsación sale). En Táctil no hay captura; en
    /// SHOW el motor responde Locked y no se entra.
    void beginKeyCapture();
    void cancelKeyCapture();
    /// Procesa la pulsación en modo captura: Esc cancela, Retroceso quita, una reservada se rechaza con motivo (sigue
    /// capturando), una repetida pide confirmación y el resto se asigna. Devuelve false si no se está capturando.
    bool handleCaptureKey(const KeyChord& chord);
    void clearKey(); ///< quita la tecla del seleccionado
    void confirmKeyReassign();
    void cancelKeyReassign();
    bool isCapturingKey() const noexcept
    {
        return capturing_;
    }
    bool hasKeyConflict() const noexcept
    {
        return conflict_.has_value();
    }
    /// Mensaje bajo el botón de tecla: la instrucción de la captura, el motivo del último rechazo o el conflicto.
    juce::String keyMessage() const;
    /// ¿Se puede capturar una tecla en esta densidad? (Táctil no: sin teclado físico.)
    bool keyCaptureAvailable() const noexcept;
    WsButton& keyButton() noexcept
    {
        return keyButton_;
    }
    WsButton& keyClearButton() noexcept
    {
        return keyClear_;
    }
    WsButton& keyReassignButton() noexcept
    {
        return keyReassign_;
    }
    WsButton& keyCancelButton() noexcept
    {
        return keyCancel_;
    }
    WsButton& noColourButton() noexcept
    {
        return noColour_;
    }

    // ---- WS-081: qué cambiará / cambios desde el recall
    /// Diferencias entre el estado vivo y el snapshot seleccionado (vacía si no hay selección).
    const SnapshotDiff& diff() const noexcept
    {
        return diff_;
    }
    /// El seleccionado es el activo: la lista se llama "Cambios desde el recall" y Actualizar guarda esos cambios.
    bool selectedIsActive() const;
    /// Despliega el detalle por parámetro ("Mostrar todo") o lo pliega.
    void setShowAll(bool showAll);
    bool showAll() const noexcept
    {
        return showAll_;
    }
    /// Los disparadores se pliegan solos si la lista de cambios se quedaría sin sitio; esto fija la elección del
    /// usuario.
    void setTriggersOpen(bool open);
    bool triggersOpen() const noexcept
    {
        return triggersOpen_;
    }
    /// Alto disponible para la lista de cambios (sirve a las pruebas de reparto).
    int diffListHeight() const noexcept
    {
        return diffListArea_.getHeight();
    }
    WsButton& triggersToggle() noexcept
    {
        return triggersToggle_;
    }
    WsButton& showAllButton() noexcept
    {
        return showAllButton_;
    }
    WsButton& recallButton() noexcept
    {
        return recall_;
    }
    WsButton& updateButton() noexcept
    {
        return update_;
    }
    /// Título de la lista: "Qué cambiará (12)", "Cambios desde el recall (3)", "Sin cambios…".
    juce::String diffHeading() const;
    ConfirmButton& deleteButton() noexcept
    {
        return delete_;
    }
    int rowCount() const noexcept
    {
        return static_cast<int>(rows_.size());
    }
    SnapshotRow* row(int index)
    {
        return rows_[static_cast<std::size_t>(index)].get();
    }

    std::function<void(CommandResult, const juce::String&)> onResult; ///< resultado + texto si fue Ok
    std::function<void(const juce::String&, NoticeClass)>
        onStatus; ///< texto para el usuario CON SU CLASE (WS-253 a: confirmación / motivo / pista / suceso)
    std::function<void()> onClose; ///< volver al Rack

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override; ///< WS-103: en modo captura se queda con todo el teclado
    void focusLost(FocusChangeType) override;        ///< WS-103: perder el foco cancela la captura

protected:
    void styleChanged() override;

private:
    class ListContent : public juce::Component
    {
    public:
        void paint(juce::Graphics&) override
        {
        }
    };

    void rebuildRows();
    void syncPending(bool force);
    void report(CommandResult result, const juce::String& okText = {});
    bool requireSelection();
    void layoutList();
    const SnapshotView* selectedView() const;
    void refreshDiff();
    void paintDiff(juce::Graphics& g, juce::Rectangle<int> area);

    IRackSource& source_;
    SnapshotId selectedId_;
    SnapshotId pendingFor_;
    bool renaming_ = false;
    bool showMode_ = false;
    SnapshotDiff diff_; ///< WS-081
    /// WS-317: las líneas del snapshot seleccionado, compuestas en `refresh()` (cada `change.snapshots`/`channels`/
    /// `plugins` y cada selección), nunca en `paint`.
    SnapshotLines lines_;
    bool showAll_ = false;                 ///< WS-081: detalle por parámetro desplegado
    bool triggersOpen_ = true;             ///< WS-081: disparadores visibles (se pliegan solos si falta sitio)
    std::optional<bool> triggersOverride_; ///< elección del usuario; vacío = automático
    juce::String recallText_, updateText_; ///< WS-081: últimos textos de los botones (para repartir el ancho)

    WsButton save_{tr("app.cues.save")};
    juce::Viewport viewport_;
    ListContent listContent_;
    std::vector<std::unique_ptr<SnapshotRow>> rows_;

    WsButton rename_{tr("app.cues.rename")};
    WsButton renameOk_{tr("app.cues.rename.ok")};
    WsButton renameCancel_{tr("app.cues.rename.cancel")};
    TextField renameEditor_;
    std::vector<std::unique_ptr<SwatchButton>> swatches_;
    WsButton prev_{juce::String::fromUTF8("\xe2\x97\x80")};
    WsButton next_{juce::String::fromUTF8("\xe2\x96\xb6")};
    WsButton recall_{tr("app.cues.recall.plain")};
    WsButton update_{tr("app.cues.update")};
    ConfirmButton delete_{tr("app.cues.delete"), false, tr("app.cues.delete.a11y")};
    NumberStepper channel_{tr("app.cues.trigger.channel"), 1, 16, false};
    NumberStepper program_{tr("app.cues.trigger.program"), 0, 127, true};
    WsButton showAllButton_{tr("app.cues.showAll")};
    WsButton triggersToggle_{tr("app.cues.triggers")};
    WsButton assign_{tr("app.cues.assign")};
    WsButton clear_{tr("app.cues.clear")};
    // WS-103
    WsButton noColour_{tr("app.cues.colour.none")};
    WsButton keyButton_{tr("app.cues.key.none")};
    WsButton keyClear_{tr("app.cues.key.clear")};
    WsButton keyReassign_{tr("app.cues.key.reassign")};
    WsButton keyCancel_{tr("app.cues.key.cancel")};
    bool capturing_ = false;
    juce::String keyReason_;                ///< último rechazo de la captura (reservada, ilegible)
    std::optional<KeyAssessment> conflict_; ///< tecla repetida pendiente de confirmar
    KeyChord conflictChord_;
    juce::String keyLayoutSig_; ///< forma de la fila de tecla: sólo se recoloca si cambia
    void refreshKeyControls();
    void endCapture();

    juce::Rectangle<int> diffHeadArea_, diffListArea_;
    juce::Rectangle<int> listHeaderArea_, panelArea_, titleArea_, colourLabelArea_, channelsArea_, pluginsArea_,
        triggerHeadingArea_, triggerInfoArea_, keyMsgArea_;
};
} // namespace backlinedsp::ui
