#pragma once

#include "backlinedsp/ui/DesignComponent.h"

#include <functional>

namespace backlinedsp::ui
{
enum class ButtonTone
{
    Neutral, ///< pulsado/encendido: `accent`
    Accent,  ///< acción principal: relleno `accent` siempre
    Bypass,  ///< encendido: `bypass` + `onBypass`
    Danger   ///< encendido: `dangerFill` + `onDanger`
};

/// Botón de icono (y opcionalmente texto) de la v2. Mide al menos `ctl` x `ctl` (44 en Normal, 56 en Táctil). Nada
/// depende de hover; la acción contextual va en pulsación larga (500 ms) o clic derecho.
///
/// API: `setIcon`, `setText` (rótulo tras el icono, o antes con `setIconTrailing`), `setToggleable`/`setToggled`,
/// `setTone`, `setAccessibleName`, `onClick`, `onLongPress`. Desactivado con `setEnabled(false)`.
/// @thread main
class IconButton : public DesignComponent, private juce::Timer
{
public:
    IconButton()
    {
        setWantsKeyboardFocus(true);
    }
    ~IconButton() override
    {
        stopTimer();
    }

    void setIcon(Icon icon);
    void setText(const juce::String& text);
    void setIconTrailing(bool trailing);
    /// WS-153 (c): botón sólo de texto (los conmutadores del filtro del historial): no pinta icono y no lo cuenta en el
    /// ancho.
    void setNoIcon(bool noIcon);
    /// WS-180 (a): aspecto de pestaña de la franja de modos de la dirección A: sin relleno ni borde, rótulo en
    /// mayúsculas con espaciado, y la pestaña activa con fondo `surface2` y subrayado de 3 px en `accent`.
    void setTabStyle(bool tab);
    void setToggleable(bool toggleable);
    void setToggled(bool toggled);
    void setTone(ButtonTone tone);
    void setAccessibleName(const juce::String& name);
    [[nodiscard]] bool isToggled() const noexcept
    {
        return toggled_;
    }
    /// WS-091: alias de `setToggled`/`isToggled` para los botones de la barra de la pantalla de plugin, que antes eran
    /// `WsButton` (`setSelected`/`isSelected`) o `StateToggle` (`isActive`). No cambian el estado al pulsar.
    void setSelected(bool selected)
    {
        setToggled(selected);
    }
    [[nodiscard]] bool isSelected() const noexcept
    {
        return toggled_;
    }
    [[nodiscard]] bool isActive() const noexcept
    {
        return toggled_;
    }
    [[nodiscard]] const juce::String& text() const noexcept
    {
        return text_;
    }
    /// WS-210: el icono vigente (las pruebas comprueban que los botones de una barra no repiten glifo).
    [[nodiscard]] Icon icon() const noexcept
    {
        return icon_;
    }

    /// Ancho que pide: `ctl` sin texto; con texto, icono + texto + relleno (nunca menos de `ctl`).
    [[nodiscard]] int idealWidth() const;
    [[nodiscard]] int iconSide() const;

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    [[nodiscard]] bool contentFits() const override;

    std::function<void()> onClick;
    std::function<void()> onLongPress;
    /// WS-091: se suelta el contacto tras una pulsación larga (la pulsación larga no dispara `onClick`). Sirve para las
    /// vistas previas que duran mientras se mantiene pulsado (WS-081).
    std::function<void()> onLongPressEnd;
    /// WS-091: el ratón entra (true) o sale (false). Sólo ratón; nada depende de ello.
    std::function<void(bool)> onHover;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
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
    void timerCallback() override;
    void activate();
    void paintTab(juce::Graphics& g);

    Icon icon_ = Icon::More;
    juce::String text_;
    bool trailing_ = false;
    bool noIcon_ = false;
    bool tab_ = false;
    bool toggleable_ = false;
    bool toggled_ = false;
    bool pressed_ = false;
    bool longPressFired_ = false;
    ButtonTone tone_ = ButtonTone::Neutral;
};
} // namespace backlinedsp::ui
