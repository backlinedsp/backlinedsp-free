#pragma once

#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/Icons.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <cstdint>
#include <functional>
#include <optional>

namespace backlinedsp::ui
{
// Botón con confirmación sin diálogo (WS-036): pulsación larga de 1 s (barra de progreso) y, si se permite, doble
// toque. Sirve para desactivar SHOW y para borrar un snapshot. Sin hover; la lógica vive en ConfirmGesture.
class ConfirmButton : public WsComponent, private juce::Timer
{
public:
    enum class Look
    {
        Standard,
        OnWarningBar, ///< sobre la barra de aviso del modo SHOW: relleno oscuro, texto de aviso
        Danger,       ///< acción destructiva
        Panic         ///< WS-050 (b): botón de pánico, rojo; encendido invierte colores y se apaga con pulsación larga
    };

    ConfirmButton(juce::String text, bool allowDoubleTap, juce::String accessibleName = {});

    void setText(const juce::String& text);
    /// Texto mientras espera el segundo toque.
    void setArmedText(const juce::String& text);
    void setLook(Look look);
    /// Interruptor con estado: encendido exige confirmar para apagarse; apagado se enciende con un toque
    /// (`activateOnTap`).
    void setActivateOnTap(bool activateOnTap);
    void setLatched(bool latched);
    bool isLatched() const noexcept
    {
        return latched_;
    }
    /// WS-091: aspecto de la v2 (tokens, Plex, icono propio y radios de `layoutFor`). Sin llamarlo el botón se pinta
    /// como en la v1 (SnapshotsView lo sigue usando así). El gesto y la accesibilidad no cambian.
    void setDesignStyle(ThemeMode mode, Density density, TextScale scale);
    /// Icono delante del texto (sólo con el aspecto v2); `std::nullopt` lo quita.
    void setIcon(std::optional<Icon> icon);
    [[nodiscard]] bool designStyled() const noexcept
    {
        return design_;
    }
    /// Ancho que pide con el aspecto v2: icono + texto + relleno, nunca menos de `ctl`.
    [[nodiscard]] int idealWidthV2() const;
    /// Atenuado: un toque sólo llama a `onBlocked` (acción bloqueada por el modo SHOW).
    void setBlocked(bool blocked);

    std::function<void()> onActivate;  ///< toque con el interruptor apagado
    std::function<void()> onConfirmed; ///< gesto de confirmación completado
    std::function<void()> onArmed;     ///< primer toque corto (la vista muestra la pista)
    std::function<void()> onBlocked;

    // Entrada con tiempo explícito: la usan los eventos de ratón/táctil y las pruebas (sin entrada simulada del SO).
    void pressAt(std::int64_t nowMs);
    void releaseAt(std::int64_t nowMs);
    void tickAt(std::int64_t nowMs);
    bool isArmed() const;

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
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    friend class ConfirmAccessibility;
    void timerCallback() override;
    void accessibilityPress();
    void paintV2(juce::Graphics& g);
    static std::int64_t now();

    juce::String text_, armedText_;
    Look look_ = Look::Standard;
    ConfirmGesture gesture_;
    bool activateOnTap_ = false;
    bool latched_ = false;
    bool blocked_ = false;
    bool swallowRelease_ = false;

    // WS-091: aspecto v2
    bool design_ = false;
    ThemeMode mode_ = ThemeMode::Dark;
    Density designDensity_ = Density::Normal;
    TextScale scale_ = TextScale::Normal;
    TokenSet tokens_ = darkTokens();
    Finish finish_ = finishFor(ThemeMode::Dark);
    LayoutMetrics lm_ = layoutFor(Density::Normal, TextScale::Normal);
    std::optional<Icon> icon_;
};
} // namespace backlinedsp::ui
