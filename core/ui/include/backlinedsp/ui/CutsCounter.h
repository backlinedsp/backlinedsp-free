#pragma once

// WS-153 (fase c) y WS-253 (a), ronda 4 (N7 = Q): el indicador único de la barra superior, «N cortes · M avisos». Es un
// botón de verdad (foco de teclado, rol de botón), no una etiqueta: tocarlo abre el panel de avisos y cortes.
// Aspectos de la parte de cortes (especificación WS-159 §1):
//  - 0 cortes: texto `fg3` con una comprobación, sin relleno;
//  - cortes antiguos: icono de aviso y texto `dangerText`, sin relleno;
//  - un corte en los últimos 60 s: insignia con relleno `dangerFill` y texto `onDanger`.
// Parte de avisos: sin avisos sin ver no se pinta (se ve el contador de cortes de siempre); con avisos sin ver añade
// «· M avisos» en ámbar (`bypassText`); si algún fallo que afecta al sonido sigue vigente, todo el indicador lleva el
// relleno `dangerFill` con el número. Sin parpadeo ni animación (en directo no distrae; N4). El estado nunca va sólo en
// el color: icono, número y palabra, y su nombre accesible dice la frase entera.
// Tres niveles de rótulo (`IndicatorLevel`, los elige `planTopBar` según el sitio): «7 cortes · 3 avisos», «7 · 3» (con
// un icono por parte) y un icono con una insignia. La zona pulsable mide el alto de la barra (44 px Normal, 56 Táctil).
// Con el audio cerrado y sin cortes no hay parte de cortes: el indicador dice «Avisos» y sigue siendo la entrada a la
// lista.
// @thread main

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/IndicatorLogic.h"
#include "backlinedsp/ui/rack/NoticeCenter.h"

#include <functional>

namespace backlinedsp::ui
{
class CutsCounter final : public DesignComponent
{
public:
    /// Ancho mínimo de la zona pulsable.
    static constexpr int kMinWidth = 88;

    CutsCounter();

    /// Estado del motor y reloj de pared (ms desde 1970) para decidir el aspecto. Sólo repinta si algo cambia.
    void setSummary(const CutsSummary& summary, std::int64_t nowWallMs);
    /// El reloj avanza (1 Hz basta): a los 60 s el relleno se quita. Sólo repinta si cambia el aspecto.
    void tick(std::int64_t nowWallMs);
    /// El panel está abierto (lo dice el nombre accesible: «Cerrar el panel de avisos y cortes»).
    void setOpen(bool open);
    /// WS-253 (a), ronda 4: lo que dicen los avisos (sin avisos sin ver no se pinta nada de ellos).
    void setAlerts(const AlertsState& alerts);
    [[nodiscard]] const AlertsState& alerts() const noexcept
    {
        return alerts_;
    }
    /// ¿Hay parte de cortes? (con el audio cerrado y sin cortes no: sólo «Avisos»). Por defecto sí.
    void setCutsVisible(bool visible);
    [[nodiscard]] bool cutsVisible() const noexcept
    {
        return cutsVisible_;
    }
    /// Nivel de rótulo con el que se pinta (lo decide el reparto de la barra).
    void setLevel(IndicatorLevel level);
    [[nodiscard]] IndicatorLevel level() const noexcept
    {
        return level_;
    }
    /// Lo que se escribe en el nivel actual (para pruebas y capturas).
    [[nodiscard]] indicator::Label label() const;
    /// El indicador está en rojo (relleno `dangerFill`): corte reciente o un fallo vigente que afecta al sonido.
    [[nodiscard]] bool filled() const noexcept;
    /// WS-258 (D1): qué icono de «nada que contar» dibujó el último `paint` (para pruebas y capturas).
    enum class IdleIcon : std::uint8_t
    {
        None, ///< el último pintado no estaba en reposo (había cortes que contar, avisos o un fallo)
        Bell  ///< la campana de los avisos, en gris: no hay nada que contar (antes de WS-258 era una «i»)
    };
    [[nodiscard]] IdleIcon idleIcon() const noexcept
    {
        return idleIcon_;
    }

    [[nodiscard]] cuts::CounterLook look() const noexcept
    {
        return look_;
    }
    [[nodiscard]] const juce::String& text() const noexcept
    {
        return text_;
    }
    [[nodiscard]] std::uint64_t total() const noexcept
    {
        return summary_.total;
    }
    /// Ancho que pide en un nivel (texto, icono y relleno). Reserva el espacio del número de avisos («99 avisos») para
    /// que el ancho no baile al cambiar la cuenta de 1 a 99. `Full` nunca mide menos de `kMinWidth`.
    [[nodiscard]] int widthFor(IndicatorLevel level) const;
    /// Ancho a nivel `Full`.
    [[nodiscard]] int idealWidth() const;
    [[nodiscard]] bool contentFits() const override;

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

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
    void refresh();
    void updateTitle();
    [[nodiscard]] juce::Rectangle<float> badgeRect() const;
    [[nodiscard]] int needFor(IndicatorLevel level, bool reserve) const;
    [[nodiscard]] int badgeBoxWidth() const;

    AlertsState alerts_;
    bool cutsVisible_ = true;
    IndicatorLevel level_ = IndicatorLevel::Full;
    CutsSummary summary_;
    std::int64_t nowMs_ = 0;
    cuts::CounterLook look_ = cuts::CounterLook::Zero;
    juce::String text_; // lo fija el constructor (WS-299)
    bool open_ = false;
    IdleIcon idleIcon_ = IdleIcon::None;
    bool pressed_ = false;
};
} // namespace backlinedsp::ui
