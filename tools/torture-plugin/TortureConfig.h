#pragma once

// Configuración sin UI del plugin de tortura (WS-020): archivo ws-torture.json junto al binario y variable de entorno
// WS_TORTURE="clave=valor,clave=valor" (la variable manda sobre el archivo). Las claves son los ids de TortureParams.h.

#include <juce_audio_processors/juce_audio_processors.h>

namespace backlinedsp::torture
{
/// Aplica "clave=valor,..." a los parámetros del procesador. Devuelve cuántas claves reconoció. Las desconocidas se
/// ignoran. Valores: número, true/false/on/off, o el nombre de la opción en los parámetros de tipo elección.
/// @thread main
int applyConfigText(juce::AudioProcessor& processor, const juce::String& text);

/// Aplica el archivo ws-torture.json (objeto plano clave -> valor) y después la variable WS_TORTURE.
/// @thread main
void applyConfigSources(juce::AudioProcessor& processor);
} // namespace backlinedsp::torture
