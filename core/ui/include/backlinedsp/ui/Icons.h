#pragma once

#include "backlinedsp/ui/IconData.h"

#include <juce_graphics/juce_graphics.h>

// WS-072 (ADR-0010, decisión 5): iconos propios vectoriales. Los trazados de IconData.h se leen una vez con
// `juce::Drawable::parseSVGPath` y se guardan en caché. @thread main (la caché no está protegida).
namespace backlinedsp::ui
{
/// Trazado del icono en la rejilla de 24 x 24 (sin escalar). Vacío sólo si el SVG fuese inválido.
[[nodiscard]] const juce::Path& iconPath(Icon icon);

/// Dibuja el icono centrado en `bounds` y escalado al lado menor (rejilla de 24 px; trazo de 1,75 px de la rejilla,
/// escalado con él). `Fill` rellena, `FillStroke` rellena y contornea, `Stroke` sólo contornea.
void drawIcon(juce::Graphics& g, Icon icon, juce::Rectangle<float> bounds, juce::Colour colour);

/// Nombre camelCase del icono (anexo D), para la galería y los lectores de pantalla.
[[nodiscard]] juce::String iconName(Icon icon);
} // namespace backlinedsp::ui
