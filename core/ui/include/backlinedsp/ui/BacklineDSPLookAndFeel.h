#pragma once

#include "backlinedsp/ui/Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace backlinedsp::ui
{
// LookAndFeel_V4 con los colores del Theme y menús emergentes que respetan la densidad (filas >= altura de control).
class BacklineDSPLookAndFeel : public juce::LookAndFeel_V4
{
public:
    BacklineDSPLookAndFeel();

    void setStyle(const Theme& theme, Density density);

    const Theme& theme() const noexcept
    {
        return theme_;
    }
    Density density() const noexcept
    {
        return density_;
    }

    juce::Font getPopupMenuFont() override;
    /// WS-249 (b), ronda 3: JUCE lo llama en el constructor de CADA ventana de menú (raíz y submenús): aquí nace la
    /// guarda de PÁNICO (ver PanicMenu.h), sin hueco.
    void preparePopupMenuWindow(juce::Component& newWindow) override;
    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
    // WS-180 (a): aspecto de la dirección A «Consola»: rejilla estricta, cero sombras, bordes de 1 px y radios mínimos.
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    void drawTickBox(juce::Graphics&, juce::Component&, float x, float y, float w, float h, bool ticked, bool isEnabled,
                     bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    void fillTextEditorBackground(juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawTextEditorOutline(juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawPopupMenuBackground(juce::Graphics&, int width, int height) override;
    void drawScrollbar(juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height, bool isScrollbarVertical,
                       int thumbStartPosition, int thumbSize, bool isMouseOver, bool isMouseDown) override;
    int getDefaultScrollbarWidth() override;
    void drawTooltip(juce::Graphics&, const juce::String& text, int width, int height) override;
    void getIdealPopupMenuItemSize(const juce::String& text, bool isSeparator, int standardMenuItemHeight,
                                   int& idealWidth, int& idealHeight) override;
    // WS-249 (b): barra de menús de la ventana (Archivo, Ver, Audio, Ayuda): superficie lisa, línea inferior de 1 px y
    // la letra de la interfaz (no el 70 % del alto de la barra).
    juce::Font getMenuBarFont(juce::MenuBarComponent&, int itemIndex, const juce::String& itemText) override;
    void drawMenuBarBackground(juce::Graphics&, int width, int height, bool isMouseOverBar,
                               juce::MenuBarComponent&) override;
    void drawMenuBarItem(juce::Graphics&, int width, int height, int itemIndex, const juce::String& itemText,
                         bool isMouseOverItem, bool isMenuOpen, bool isMouseOverBar, juce::MenuBarComponent&) override;

private:
    float radius() const noexcept;
    Theme theme_;
    Density density_ = Density::Normal;
};
} // namespace backlinedsp::ui
