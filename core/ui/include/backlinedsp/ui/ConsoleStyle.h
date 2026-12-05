#pragma once

#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/TypeScale.h"

#include <juce_graphics/juce_graphics.h>

// WS-180 (e): utilidades de pintado del lenguaje «Consola» para las vistas que no se rediseñan (Cues, Canales,
// Dispositivo, Mapping, Ajustes, biblioteca...): cabeceras de lista en mayúsculas espaciadas, panel plano de 1 px con
// radio mínimo y velo de las capas modales. Todo sale de los tokens (`Theme`, `tokensFor`); ningún color suelto.
namespace backlinedsp::ui::console
{
/// Fuente de las cabeceras de listas, tablas y secciones (12 px de em, mayúsculas espaciadas, seminegrita).
inline juce::Font headerFont(Density d)
{
    return FontRegistry::instance().consoleFont(ConsoleRole::TableHeader, d);
}

/// Número en bloque inverso (número de canal, de cue): 24 px mono (`ConsoleRole::ChannelNumber`).
inline juce::Font numberFont(Density d)
{
    return FontRegistry::instance().consoleFont(ConsoleRole::ChannelNumber, d);
}

/// Texto de una cabecera: en mayúsculas (la fuente añade el espaciado).
///
/// `juce::String::toUpperCase` no pasa a mayúscula las vocales acentuadas ni la «ñ» con la configuración regional C de
/// Windows («Envíos» quedaba «ENVíOS»), así que el intervalo Latin-1 se convierte aquí (0xE0-0xFE salvo 0xF7: -0x20).
inline juce::String headerText(const juce::String& text)
{
    juce::String out;
    for (auto it = text.getCharPointer(); !it.isEmpty();)
    {
        auto c = it.getAndAdvance();
        if (c >= 0xE0 && c <= 0xFE && c != 0xF7)
            c -= 0x20;
        else if (c < 0x80)
            c = juce::CharacterFunctions::toUpperCase(c);
        out += juce::String::charToString(c);
    }
    return out;
}

/// Cabecera de lista o tabla: mayúsculas espaciadas en `fg2` (AA sobre las cuatro superficies).
inline void drawHeader(juce::Graphics& g, const Theme& theme, Density d, const juce::String& text,
                       juce::Rectangle<int> area, juce::Justification justification = juce::Justification::centredLeft)
{
    g.setColour(theme.textSecondary());
    g.setFont(headerFont(d));
    g.drawFittedText(headerText(text), area, justification, 1);
}

/// Ancho de una cabecera ya en mayúsculas.
inline int headerWidth(Density d, const juce::String& text)
{
    juce::GlyphArrangement ga;
    ga.addLineOfText(headerFont(d), headerText(text), 0.0f, 0.0f);
    return static_cast<int>(std::ceil(ga.getBoundingBox(0, -1, true).getWidth()));
}

/// Panel plano: relleno `fill` y borde de 1 px `border` con el radio mínimo del tema.
inline void drawPanel(juce::Graphics& g, const Theme& theme, juce::Rectangle<float> area, juce::Colour fill,
                      juce::Colour border)
{
    const float r = theme.cornerRadius();
    g.setColour(fill);
    g.fillRoundedRectangle(area, r);
    g.setColour(border);
    g.drawRoundedRectangle(area.reduced(0.5f), r, 1.0f);
}

/// Velo de las capas modales (antes `Colours::black` al 62 %): el pozo del medidor del tema (`meterTrack`, el negro de
/// la consola) al 62 %, sin color suelto.
inline juce::Colour scrim(const Theme& theme)
{
    return Theme::colour(tokensFor(theme.mode()).meterTrack).withAlpha(0.62f);
}
} // namespace backlinedsp::ui::console
