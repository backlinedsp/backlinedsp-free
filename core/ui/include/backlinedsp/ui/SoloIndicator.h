#pragma once

// WS-252 (c): indicador de solo de la barra superior (maqueta 2 de la revisión WS-181 v1). Con algún solo puesto dice
// por dónde suena: «ESCUCHA · Voz» (relleno de acento, ámbar) si va por las salidas de escucha y «SOLO EN LA PA · Voz»
// (relleno de peligro, rojo) si los solos suenan en la PA, que oye el público. Con varios, «… · 3 canales». Es un botón
// de verdad (foco de teclado, rol de botón): tocarlo quita todos los solos. El estado nunca va sólo en el color: icono
// (auriculares o aviso) y palabras. La zona pulsable mide el alto de la barra (44 px Normal, 56 Táctil).
// @thread main

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/rack/ListenLogic.h"

#include <functional>

namespace backlinedsp::ui
{
class SoloIndicator final : public DesignComponent
{
public:
    /// Ancho mínimo de la zona pulsable.
    static constexpr int kMinWidth = 88;
    /// Rótulo más ancho que el indicador pide (WS-253 ronda 7): «SOLO EN LA PA · » y diez «M». Más ancho se recorta con
    /// «…».
    static constexpr const char* kWidestText = "SOLO EN LA PA \xc2\xb7 MMMMMMMMMM";

    /// WS-253 (ronda 7b): con poco sitio el nombre del canal cede: se mide con este número de «M» seguidas de «…» (el
    /// nombre real enseña tantas letras como quepan en ese ancho).
    static constexpr int kNameFloorChars = 6;

    SoloIndicator();

    void setChip(const listen::SoloChip& chip);
    [[nodiscard]] const listen::SoloChip& chip() const noexcept
    {
        return chip_;
    }
    [[nodiscard]] const juce::String& text() const noexcept
    {
        return text_;
    }
    /// Ancho que pide el texto con su icono y relleno, acotado al de `kWidestText` (nunca menos de `kMinWidth`); 0 si
    /// no hay solos.
    [[nodiscard]] int idealWidth() const;
    /// Ancho MÍNIMO (ronda 7b): el rótulo con el nombre del canal recortado con «…» al ancho de `kNameFloorChars` «M».
    /// «N canales» y el prefijo («SOLO EN LA PA» / «ESCUCHA») con su icono no se recortan nunca. Nunca más que
    /// `idealWidth()`; 0 si no hay solos.
    [[nodiscard]] int minWidth() const;
    /// El texto del rótulo cabe ENTERO en el ancho actual (sin «…»). Sirve a las pruebas de «N canales».
    [[nodiscard]] bool textFits() const;

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    [[nodiscard]] bool contentFits() const override;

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
    void styleChanged() override
    {
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    [[nodiscard]] juce::Rectangle<float> badgeRect() const;
    [[nodiscard]] int textAreaWidth() const;

    listen::SoloChip chip_;
    juce::String text_;
    bool pressed_ = false;
};
} // namespace backlinedsp::ui
