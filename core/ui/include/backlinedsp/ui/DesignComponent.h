#pragma once

#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/Icons.h"
#include "backlinedsp/ui/LayoutMetrics.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <string>

// WS-072 (ADR-0010): base de los componentes del sistema de diseño v2. Guarda tema, densidad y tamaño de texto, y
// ofrece los tokens de color, las métricas de tarjeta y las fuentes de Plex. Todo vive en el hilo de mensajes
// (`@thread main`); ningún componente toca el motor ni el hilo de audio.
namespace backlinedsp::ui
{
/// Texto UTF-8 de C++ a juce::String.
inline juce::String ws(std::string_view utf8)
{
    return juce::String::fromUTF8(utf8.data(), static_cast<int>(utf8.size()));
}

class DesignComponent : public juce::Component
{
public:
    void setStyle(ThemeMode mode, Density density, TextScale scale);
    [[nodiscard]] ThemeMode themeMode() const noexcept
    {
        return mode_;
    }
    [[nodiscard]] Density density() const noexcept
    {
        return density_;
    }
    [[nodiscard]] TextScale textScale() const noexcept
    {
        return scale_;
    }
    [[nodiscard]] const TokenSet& tokens() const noexcept
    {
        return tokens_;
    }
    [[nodiscard]] const LayoutMetrics& metrics() const noexcept
    {
        return metrics_;
    }
    /// Reglas de acabado del tema activo (WS-116 b): bordes, relieve, medidor, relleno neutro, inversión.
    [[nodiscard]] const Finish& finish() const noexcept
    {
        return finish_;
    }

    /// Relleno de un control operable (barra de parámetro, vástago del fader): `accent`, o `fg2` en los temas de
    /// relleno neutro (Estudio, Consola) salvo mientras se arrastra (`active`).
    [[nodiscard]] std::uint32_t operableFill(bool active) const noexcept
    {
        return finish_.neutralFill && !active ? tokens_.fg2 : tokens_.accent;
    }
    /// Borde de un control en reposo (botón, caja): `line` en los clásicos y Consola, `lineStrong` en Estudio y
    /// Escenario.
    [[nodiscard]] std::uint32_t controlBorder() const noexcept
    {
        return finish_.controlBorderStrong ? tokens_.lineStrong : tokens_.line;
    }
    /// Línea superior de luz de un control con relieve (Consola); no hace nada si el tema es plano.
    void paintRelief(juce::Graphics& g, juce::Rectangle<float> area, float radius) const;

    /// Interactivo = objetivo táctil: la auditoría exige `minTouchSide()` en ambos lados.
    [[nodiscard]] virtual bool isInteractive() const
    {
        return false;
    }
    [[nodiscard]] int minTouchSide() const noexcept
    {
        return metrics_.ctl;
    }
    /// La auditoría de la galería pregunta si el texto propio cabe sin recortarse.
    [[nodiscard]] virtual bool contentFits() const
    {
        return true;
    }

    static juce::Colour colour(std::uint32_t argb) noexcept
    {
        return juce::Colour(static_cast<juce::uint32>(argb));
    }

protected:
    virtual void styleChanged()
    {
    }
    /// `false` si el componente da a sus hijos un tema propio (la fila de cada tema de la galería, WS-116 b).
    [[nodiscard]] virtual bool cascadesStyle() const
    {
        return true;
    }
    [[nodiscard]] juce::Font font(TypeRole role) const;
    /// WS-180 (a): fuente de la escala de la consola (marca, título de cue, pestañas de modo...).
    [[nodiscard]] juce::Font consoleFont(ConsoleRole role) const;
    [[nodiscard]] int lineOf(TypeRole role) const;
    [[nodiscard]] static int textWidth(const juce::Font& f, const juce::String& s);
    /// Anillo de foco: borde de 2 px `accent`, por dentro de `area`.
    void paintFocusRing(juce::Graphics& g, juce::Rectangle<float> area, float radius) const;

private:
    ThemeMode mode_ = ThemeMode::Dark;
    Density density_ = Density::Normal;
    TextScale scale_ = TextScale::Normal;
    TokenSet tokens_ = darkTokens();
    Finish finish_ = finishFor(ThemeMode::Dark);
    LayoutMetrics metrics_ = layoutFor(Density::Normal, TextScale::Normal);
};
} // namespace backlinedsp::ui
