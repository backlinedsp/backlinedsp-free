#pragma once

// Puente entre `juce::KeyPress` y el `KeyChord` puro de rack/KeyMap.h (WS-059). Las pruebas construyen `juce::KeyPress`
// en código y los pasan por el mismo manejador que usa la ventana; nunca se envía entrada simulada al sistema.

#include "backlinedsp/ui/rack/KeyMap.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace backlinedsp::ui
{
/// Traduce una pulsación. `primary` = Ctrl en Windows/Linux y Cmd en macOS. Los corchetes se reconocen por el carácter
/// escrito aunque el teclado los pida con AltGr (Ctrl+Alt en Windows). Key::None si la tecla no está en el mapa.
[[nodiscard]] KeyChord chordFromKeyPress(const juce::KeyPress& key);

/// Operación inversa, para construir pulsaciones en pruebas y capturas.
[[nodiscard]] juce::KeyPress keyPressFromChord(const KeyChord& chord);
} // namespace backlinedsp::ui
