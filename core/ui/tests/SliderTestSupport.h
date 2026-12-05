#pragma once

// WS-277 (b): gestos de prueba sobre `LevelSlider` con el comportamiento nuevo: SÓLO EL MANDO agarra (un toque en el
// carril no hace nada). Antes los tests «tocaban» el carril en un nivel (`pressAt` y `releaseAt` en la x de ese nivel);
// ahora agarran el mando donde está, lo arrastran hasta el nivel y sueltan. Eventos sintéticos de JUCE (sin entrada del
// sistema).

#include "backlinedsp/ui/ChainOutputColumn.h"

namespace backlinedsp::ui
{
/// Agarra el mando donde está (no cambia el valor).
inline void pressThumb(LevelSlider& slider)
{
    slider.pressAt(slider.xForDb(slider.valueDb()));
}

/// Agarra el mando, lo arrastra hasta la posición `x` y suelta ahí.
inline void dragSliderToX(LevelSlider& slider, float x)
{
    pressThumb(slider);
    slider.dragAt(x);
    slider.releaseAt(x);
}
} // namespace backlinedsp::ui
