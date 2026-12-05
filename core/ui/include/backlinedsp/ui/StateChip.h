#pragma once

#include "backlinedsp/ui/DesignComponent.h"

namespace backlinedsp::ui
{
enum class ChipKind
{
    Neutral, ///< info, `fg2`
    Ok,      ///< dentro, señal: icono `check`, `okText`
    Warn,    ///< cerca del límite: icono `warning`, `accentText`
    Danger,  ///< fallo, excede: icono `error`, `dangerText`
    Bypass,  ///< icono `bypass`, `bypassText`
    Lock     ///< SHOW, «safe»: icono `lock`, `lockText`
};

/// Etiqueta de estado de la v2 (pastilla). El color nunca va solo: siempre lleva icono y palabra. Es informativa (no
/// recibe toques), así que no tiene objetivo táctil mínimo; su alto es una línea de `caption` más 8 px.
///
/// API: `setKind`, `setText`; `idealWidth()` y `chipHeight()` para que el contenedor la dimensione.
/// @thread main
class StateChip : public DesignComponent
{
public:
    void setKind(ChipKind kind);
    void setText(const juce::String& text);
    [[nodiscard]] ChipKind kind() const noexcept
    {
        return kind_;
    }
    [[nodiscard]] const juce::String& text() const noexcept
    {
        return text_;
    }

    [[nodiscard]] int chipHeight() const;
    [[nodiscard]] int idealWidth() const;
    [[nodiscard]] bool contentFits() const override
    {
        return getWidth() >= idealWidth();
    }

    static Icon iconFor(ChipKind kind) noexcept;
    [[nodiscard]] std::uint32_t textColourFor(ChipKind kind) const noexcept;

    void paint(juce::Graphics&) override;

protected:
    void styleChanged() override
    {
        repaint();
    }

private:
    ChipKind kind_ = ChipKind::Neutral;
    juce::String text_;
};
} // namespace backlinedsp::ui
