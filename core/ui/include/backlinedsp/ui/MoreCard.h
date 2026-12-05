#pragma once

#include "backlinedsp/ui/DesignComponent.h"

#include <functional>
#include <vector>

namespace backlinedsp::ui
{
/// Lo que resume la tarjeta «+N más» de los plugins que no caben en la tira.
struct MoreSummary
{
    int hidden = 0;             ///< N
    int bypassed = 0;           ///< cuántos ocultos están en bypass
    int failed = 0;             ///< cuántos ocultos fallan
    double latencyMs = 0.0;     ///< su latencia sumada (0 = no se enseña)
    std::vector<int> positions; ///< sus posiciones en la cadena, base 1
    bool showMode = false;      ///< modo SHOW activo (informativo: desde WS-114 b el destino es siempre «Cadena»)
};

/// Texto del título: «+3 más».
[[nodiscard]] std::string moreTitleText(int hidden);
/// Posiciones como «4, 5, 7».
[[nodiscard]] std::string morePositionsText(const std::vector<int>& positions);

/// Tarjeta «+N más»: último elemento de la zona de tarjetas, de alto compacto, fondo `surface` y borde de trazos
/// `lineStrong`. «+N más» en `bodyStrong`; detrás, en `caption`, cuántos están en bypass (icono `bypass`), cuántos
/// fallan (icono `error`, `dangerText`), la latencia sumada y las posiciones; no muestra las cuentas a cero. A la
/// derecha, `chevronRight` con «Cadena» (o «Abrir» con SHOW). Si falta sitio se pierden primero las posiciones, luego
/// la latencia; el título y el destino se conservan. Un toque lanza `onActivate` (abre la Vista Cadena del canal con el
/// foco en el primer oculto).
///
/// API: `setSummary`, `onActivate`; alto = `cardCompact`. @thread main
class MoreCard : public DesignComponent
{
public:
    MoreCard()
    {
        setWantsKeyboardFocus(true);
    }

    void setSummary(MoreSummary summary);
    [[nodiscard]] const MoreSummary& summary() const noexcept
    {
        return summary_;
    }
    [[nodiscard]] int preferredHeight() const
    {
        return metrics().cardCompact;
    }
    [[nodiscard]] int idealWidth() const;

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    [[nodiscard]] bool contentFits() const override;

    std::function<void()> onActivate;

    void paint(juce::Graphics&) override;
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
    struct Segment
    {
        bool hasIcon = false;
        Icon icon = Icon::Info;
        std::uint32_t colour = 0;
        juce::String text;
        int width = 0;
    };
    [[nodiscard]] std::vector<Segment> detailSegments() const;
    [[nodiscard]] juce::String destinationText() const;
    void activate();

    MoreSummary summary_;
};
} // namespace backlinedsp::ui
