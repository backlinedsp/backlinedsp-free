#pragma once

#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/ThemeTokens.h"

#include <algorithm>

#include <juce_graphics/juce_graphics.h>

namespace backlinedsp::ui
{
// Tema de la UI: paleta (oscura por defecto o clara), conversión a juce::Colour y tipografías.
// Los widgets no usan colores sueltos: todo sale de aquí (tokens en ThemeTokens.h).
class Theme
{
public:
    // Familias preparadas para las fuentes del diseño. Si no están instaladas se usa la del sistema
    // (no se incluyen binarios de fuentes en el repo).
    static constexpr const char* fontFamily = "Inter";
    static constexpr const char* monoFontFamily = "JetBrains Mono";

    explicit Theme(ThemeMode mode = ThemeMode::Dark) noexcept : mode_(mode), palette_(paletteFor(mode))
    {
    }

    ThemeMode mode() const noexcept
    {
        return mode_;
    }
    const Palette& palette() const noexcept
    {
        return palette_;
    }
    Finish finish() const noexcept
    {
        return finishFor(mode_);
    }
    /// WS-180 (e): radio de esquina de paneles, filas y controles (el del acabado del tema, mínimo 1 px: 2 px en los
    /// clásicos) y grosor de los bordes: 1 px de reposo y +1 px para lo seleccionado o con foco (la forma que lo
    /// distingue además del color).
    float cornerRadius() const noexcept
    {
        return static_cast<float>(std::max(1, finishFor(mode_).radiusCard));
    }
    float hairline() const noexcept
    {
        return static_cast<float>(std::max(1, finishFor(mode_).controlBorderPx));
    }
    float emphasisBorder() const noexcept
    {
        return hairline() + 1.0f;
    }
    /// Borde de un estado que debe verse de lejos aunque no se mire el color (PÁNICO activo): +1 px sobre
    /// `emphasisBorder` (3 px en los clásicos, como antes de WS-180 e).
    float emphasisBorderStrong() const noexcept
    {
        return emphasisBorder() + 1.0f;
    }
    Theme toggled() const noexcept
    {
        return Theme(mode_ == ThemeMode::Dark ? ThemeMode::Light : ThemeMode::Dark);
    }

    static juce::Colour colour(std::uint32_t argb) noexcept
    {
        return juce::Colour(static_cast<juce::uint32>(argb));
    }

    juce::Colour background() const noexcept
    {
        return colour(palette_.background);
    }
    juce::Colour surface() const noexcept
    {
        return colour(palette_.surface);
    }
    juce::Colour surfaceRaised() const noexcept
    {
        return colour(palette_.surfaceRaised);
    }
    juce::Colour outline() const noexcept
    {
        return colour(palette_.outline);
    }
    juce::Colour textPrimary() const noexcept
    {
        return colour(palette_.textPrimary);
    }
    juce::Colour textSecondary() const noexcept
    {
        return colour(palette_.textSecondary);
    }
    juce::Colour selection() const noexcept
    {
        return colour(palette_.selection);
    }
    /// WS-180 (e): colores de TEXTO de estado (verde, aviso, peligro), los tokens `okText`, `bypassText` y `dangerText`
    /// (AA sobre las cuatro superficies en los tres temas). Para rellenos se usa `stateFill`/`palette()`.
    juce::Colour okText() const noexcept
    {
        return colour(tokensFor(mode_).okText);
    }
    juce::Colour warnText() const noexcept
    {
        return colour(tokensFor(mode_).bypassText);
    }
    juce::Colour dangerText() const noexcept
    {
        return colour(tokensFor(mode_).dangerText);
    }
    /// Color del foco de teclado (WS-141): el único azul de la interfaz.
    juce::Colour focusRing() const noexcept
    {
        return colour(focusRingColour(mode_));
    }
    /// Anillo de foco de 2 px dentro de `area` con un halo interior de 1 px del color de fondo, para que se distinga
    /// también sobre el relleno ámbar de lo seleccionado. Se pinta DESPUÉS del borde o relleno del elemento.
    void paintFocusRing(juce::Graphics& g, juce::Rectangle<float> area, float radius) const;
    juce::Colour stateFill(ControlState s) const noexcept
    {
        return colour(stateColour(palette_, s));
    }
    juce::Colour stateText(ControlState s) const noexcept
    {
        return colour(stateTextColour(palette_, s));
    }

    // Familia resuelta: la preferida si el sistema la tiene; si no, la sans/mono por defecto.
    static juce::String resolvedUiFamily();
    static juce::String resolvedMonoFamily();

    juce::Font uiFont(Density d, bool bold = false) const;
    juce::Font monoFont(Density d) const;
    /// Igual que `uiFont`/`monoFont` pero con otra altura. NO usar `Font::withHeight` sobre ellas: en JUCE 8 pierde la
    /// familia y el título cae en una fuente con serifas (H11, WS-141).
    juce::Font uiFontAt(Density d, float height, bool bold = false) const;
    juce::Font monoFontAt(Density d, float height) const;

private:
    ThemeMode mode_;
    Palette palette_;
};
} // namespace backlinedsp::ui
