#pragma once

// WS-252 (c): control «Nivel» del bloque «Escucha (auriculares)» (Canales › Dispositivo, maqueta 1 de la revisión
// WS-181 v1): pista horizontal en dB con su tirador, el valor («−10,0 dB») y, debajo, el medidor del bus de escucha
// (`meters.listen`). Zona táctil de al menos el alto de un control (44 px Normal / 56 px Táctil); sin hover. WS-277
// (b): SÓLO EL MANDO agarra (zona invisible de al menos `ctl` a lo largo de la pista) y se arrastra sin salto; un clic
// o toque en la pista no cambia el nivel. Rueda del ratón: sólo el eje vertical, rueda arriba = más nivel, 1 dB por
// muesca (0,5 con Mayús, el paso de la pista; panel táctil, 12 dB por unidad), con la salvaguarda de no robar el
// desplazamiento del padre (`FaderGrip`). Flechas (1 dB; con Mayús 0,5 dB, el paso de la pista) y doble toque SOBRE EL
// MANDO o Inicio = −10 dB. El agarre pertenece al puntero que lo abrió y se ancla al puntero en pantalla (ver
// `FaderGrip.h`). @thread main

#include "backlinedsp/ui/FaderGrip.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/WsComponent.h"

#include <functional>
#include <optional>

namespace backlinedsp::ui
{
class ListenLevelBar : public WsComponent
{
public:
    static constexpr float kMinLevelDb = -40.0f; ///< extremo izquierdo de la pista
    static constexpr float kMaxLevelDb = 6.0f;   ///< el motor limita la escucha a +6 dB
    static constexpr float kDefaultDb = -10.0f;  ///< valor de fábrica
    static constexpr float kStepDb = 0.5f;

    ListenLevelBar();

    /// Fija el valor sin avisar (viene del motor). Ignora el cambio mientras se arrastra, para no pelearse con el dedo.
    void setValueDb(float db);
    [[nodiscard]] float valueDb() const noexcept
    {
        return valueDb_;
    }
    /// Medidor del bus de escucha; `nullopt` = el motor no lo publica (se dibuja vacío).
    void setMeter(const std::optional<MeterLevels>& levels);
    /// Atenúa el control cuando no hay escucha designada (no hay nivel que ajustar).
    void setActive(bool active);
    [[nodiscard]] bool active() const noexcept
    {
        return active_;
    }
    /// Alto que necesita: un control más la franja del medidor.
    [[nodiscard]] int idealHeight() const;
    /// Fracción (0..1) de la pista en la que está el valor.
    [[nodiscard]] static float fractionOf(float db) noexcept;
    [[nodiscard]] static float dbOf(float fraction) noexcept;
    /// Zona de la pista (para pruebas) y del medidor.
    [[nodiscard]] juce::Rectangle<int> trackArea() const;
    [[nodiscard]] juce::Rectangle<int> meterArea() const;
    [[nodiscard]] const std::optional<MeterLevels>& meter() const noexcept
    {
        return meter_;
    }

    std::function<void(float)> onValueChanged; ///< el técnico movió el nivel (ya cuantizado a `kStepDb`)

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void moved() override;
    void resized() override;
    /// ¿Puede el puntero (tipo, índice) tocar el agarre abierto? Sin agarre, cualquiera; con él, sólo su dueño.
    [[nodiscard]] bool acceptsPointer(int sourceType, int sourceIndex) const noexcept
    {
        return grip_.acceptsPointer(sourceType, sourceIndex);
    }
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
    /// Ocultarlo, desactivarlo o sacarlo del padre con un arrastre abierto lo cierra.
    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void enablementChanged() override;
    void styleChanged() override
    {
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    friend struct FaderTestAccess;
    [[nodiscard]] bool admits(const juce::MouseEvent& e);
    [[nodiscard]] float thumbCentreX() const;
    void setFromX(float x);
    void commit(float db);
    [[nodiscard]] int valueTextWidth() const;
    [[nodiscard]] juce::Rectangle<int> sliderArea() const;

    float valueDb_ = kDefaultDb;
    bool active_ = true;
    bool dragging_ = false;
    FaderGrip grip_{*this, FaderGrip::Axis::Horizontal, [this] { return thumbCentreX(); }};
    std::optional<MeterLevels> meter_;
    int lastRmsPx_ = -1, lastPeakPx_ = -1;
};
} // namespace backlinedsp::ui
