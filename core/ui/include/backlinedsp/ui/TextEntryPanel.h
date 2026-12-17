#pragma once

// WS-083: panel en línea para pedir un nombre (y, opcionalmente, una descripción): «Nueva colección», «Renombrar» y
// «Guardar como plantilla». No es un diálogo del sistema ni una ventana: es un componente que cubre a su padre, con
// velo, caja centrada, resumen, campo(s) de texto, un aviso de error y los botones Aceptar / Cancelar (44 / 56 px).
// Quien lo abre decide si el texto vale: `onSubmit` devuelve el motivo del rechazo (el panel sigue abierto y lo enseña)
// o una cadena vacía (el panel se cierra).

#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"

#include <functional>

namespace backlinedsp::ui
{
class TextEntryPanel final : public WsComponent
{
public:
    struct Config
    {
        juce::String title;
        juce::String summary; ///< texto bajo el título (p. ej. «3 plugins · 4,1 ms a 48 kHz»); puede ir vacío
        juce::String nameLabel = tr("app.shell.entry.name");
        juce::String initialName;
        bool withDescription = false;
        juce::String descriptionLabel = tr("app.shell.entry.descriptionOptional");
        juce::String initialDescription;
        juce::String confirmText = tr("app.shell.entry.confirm");
    };

    TextEntryPanel();

    void open(const Config& config);
    void close();
    [[nodiscard]] bool isOpen() const noexcept
    {
        return isVisible();
    }
    void setError(const juce::String& text);
    [[nodiscard]] const juce::String& error() const noexcept
    {
        return error_;
    }
    [[nodiscard]] juce::String name() const
    {
        return name_.getText();
    }
    [[nodiscard]] juce::String description() const
    {
        return description_.getText();
    }
    /// Escribe en los campos (las pruebas y `runAction` no usan el teclado).
    void setName(const juce::String& text);
    void setDescription(const juce::String& text);
    /// Lo que hace «Aceptar»: true si se cerró.
    bool submit();
    void cancel();

    WsButton& confirmButton() noexcept
    {
        return confirm_;
    }
    WsButton& cancelButton() noexcept
    {
        return cancel_;
    }
    [[nodiscard]] juce::Rectangle<int> boxBounds() const noexcept
    {
        return box_;
    }
    [[nodiscard]] const juce::String& title() const noexcept
    {
        return config_.title;
    }
    [[nodiscard]] const juce::String& summary() const noexcept
    {
        return config_.summary;
    }

    /// Devuelve el motivo del rechazo, o vacío si lo acepta.
    std::function<juce::String(const juce::String& name, const juce::String& description)> onSubmit;
    std::function<void()> onCancel;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

protected:
    void styleChanged() override;

private:
    juce::TextLayout wrapped(const juce::String& text, juce::Colour colour, int width) const;
    void styleEditor(juce::TextEditor& editor);

    Config config_;
    juce::String error_;
    TextField name_, description_;
    WsButton confirm_{tr("app.shell.entry.confirm")};
    WsButton cancel_{tr("app.shell.action.cancel")};
    juce::Rectangle<int> box_, titleArea_, summaryArea_, nameCaption_, descCaption_, errorArea_;
};
} // namespace backlinedsp::ui
