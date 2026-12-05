#pragma once

// WS-219 (b3): `HoldButton` pasa sin cambios de `PluginScreen.h` a su propia cabecera para que la franja de entrada
// (`PanelSideColumns.h`) también la use («Escuchar entrada»).

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/Icons.h"

#include <functional>
#include <optional>

namespace backlinedsp::ui
{
/// WS-079: botón que se mantiene pulsado ("Escuchar sin plugin"). `onPress` al apretar y `onRelease` al soltar (o al
/// perder el contacto, ocultarse o soltar la tecla). Nada depende de hover; en Táctil es una pulsación mantenida.
class HoldButton : public DesignComponent
{
public:
    HoldButton()
    {
        setWantsKeyboardFocus(true);
        watch_.onTick = [this]
        {
            if (held_ && !pressCauseActive())
            {
                if (pending_)
                    finishPointerPress(); // WS-229 (c): se perdió el mouseUp: cuenta como soltar ahora
                else
                    release();
            }
        };
    }
    void setText(const juce::String& text);
    void setIcon(Icon icon);
    Icon icon() const noexcept ///< WS-141: para comprobar que «Escuchar» no comparte glifo con otro botón
    {
        return icon_;
    }
    void setActive(bool active); ///< pintado como encendido (el bypass lo puso este botón)
    /// WS-219 (b3): con `false` el botón no se enciende por estar pulsado, sólo con `setActive` (el estado publicado):
    /// «Escuchar entrada» no se ve encendido si el motor la rechazó. Por defecto `true`.
    void setPaintHeld(bool paintHeld);
    /// WS-229 (c): modo «un toque fija / mantener es momentáneo». Un toque corto (< `kLongPressMs`) deja el botón
    /// encendido y fijo; otro toque lo apaga. Mantener `kLongPressMs` o más actúa sólo mientras se aprieta. Con
    /// Espacio o Intro alterna (no hay momentáneo por teclado). Fijo, perder el foco o el `mouseUp` NO lo apaga; sí
    /// ocultarse, deshabilitarse o `release()`. Por defecto `false` (el comportamiento de siempre).
    void setLatching(bool latching);
    [[nodiscard]] bool latching() const noexcept
    {
        return latching_;
    }
    [[nodiscard]] bool latched() const noexcept ///< encendido y fijo (sin nada pulsado)
    {
        return held_ && latched_;
    }
    static constexpr int kLongPressMs = 500;
    /// Reloj en milisegundos (sustituible en las pruebas: el umbral no se prueba durmiendo).
    std::function<std::int64_t()> clock;
    /// WS-219 (c): «lo mantiene otro cliente»: sólo el contorno y el icono de acento sobre el fondo normal (con
    /// `active` o pulsado el relleno de acento manda).
    void setOutlined(bool outlined);
    /// WS-219 (c): el encendido usa `accent` (como el aviso de la tira del Rack) en vez de `bypass` (por defecto, el de
    /// siempre).
    void setAccentTone(bool accent);
    [[nodiscard]] bool active() const noexcept
    {
        return active_;
    }
    [[nodiscard]] bool outlined() const noexcept
    {
        return outlined_;
    }
    /// WS-139: sin rótulo sólo se pinta el icono (fila única estrecha); el nombre accesible sigue siendo el texto.
    void setShowText(bool show);
    const juce::String& text() const noexcept
    {
        return text_;
    }
    bool held() const noexcept
    {
        return held_;
    }
    int idealWidth() const;
    bool isInteractive() const override
    {
        return true;
    }
    bool contentFits() const override
    {
        return !showText_ || getWidth() >= idealWidth();
    }

    /// Lo que hacen el ratón, el dedo y el teclado; también las pruebas.
    void press();
    void release();
    /// WS-219 (b3, H7): ¿sigue físicamente activa la CAUSA de la pulsación? Con ratón o dedo, la fuente de entrada que
    /// pulsó sigue con un botón o contacto abajo; con Espacio o Intro, la tecla sigue abajo; una pulsación por la API
    /// (`press()`) no tiene causa física y cuenta como activa. Un vigilante propio (cada 250 ms mientras está pulsado)
    /// suelta si se perdió (mouseUp que no llegó, ventana inactiva...). `causeProbe` sustituye la comprobación real
    /// (pruebas offscreen, donde no hay ratón real).
    [[nodiscard]] bool pressCauseActive() const;
    std::function<bool()> causeProbe;
    /// Qué lectura decide si el puntero sigue pulsado: con un RATÓN, sólo la lectura física del botón (si el `mouseUp`
    /// se pierde, el estado de la fuente puede quedar obsoleto); con un dedo o un lápiz, el `isDragging()` de esa
    /// fuente (la lectura de botones de ratón no refleja un contacto). Pura, para fijarla en las pruebas.
    enum class PointerCheck : std::uint8_t
    {
        PhysicalButton,
        InputSource
    };
    [[nodiscard]] static PointerCheck pointerCheckFor(juce::MouseInputSource::InputSourceType type) noexcept;

    std::function<void()> onPress;
    std::function<void()> onRelease;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    bool keyStateChanged(bool isKeyDown) override;
    void enablementChanged() override;
    void visibilityChanged() override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override;

protected:
    void styleChanged() override
    {
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    juce::String text_;
    Icon icon_ = Icon::Bypass;
    bool held_ = false;
    bool latching_ = false;
    bool latched_ = false;     ///< fijo tras un toque corto
    bool pending_ = false;     ///< (latching) hay un contacto de puntero abajo sin decidir si es toque o mantener
    bool offOnUp_ = false;     ///< (latching) el contacto actual apaga un fijo al soltar
    bool keyDownSeen_ = false; ///< (latching) la tecla ya alternó: ignora el auto-repetir
    std::int64_t downAt_ = 0;
    std::int64_t nowMs() const;
    void finishPointerPress();
    bool heldByKey_ = false;
    enum class Cause : std::uint8_t
    {
        None, ///< `press()` por la API
        Pointer,
        Key
    };
    Cause cause_ = Cause::None;
    std::optional<juce::MouseInputSource> pointer_; ///< la fuente de entrada (ratón o dedo) que pulsó
    int causeKey_ = 0;
    struct Watch : juce::Timer
    {
        std::function<void()> onTick;
        void timerCallback() override
        {
            if (onTick)
                onTick();
        }
    };
    Watch watch_;
    bool active_ = false;
    bool paintHeld_ = true;
    bool outlined_ = false;
    bool accentTone_ = false;
    bool showText_ = true;
};
} // namespace backlinedsp::ui
