#pragma once

// WS-277 (b): acceso de prueba a las costuras privadas de `FaderGrip` (el mecanismo de agarre común de `BigFader`,
// `LevelSlider` y `ListenLevelBar`). JUCE no deja fabricar en un test un segundo `MouseInputSource`, así que los tests
// sustituyen la identidad del puntero de un evento y la consulta «¿sigue pulsado el dueño?».

#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/ChainOutputColumn.h"
#include "backlinedsp/ui/FaderGrip.h"
#include "backlinedsp/ui/ListenLevelBar.h"

#include <functional>
#include <utility>

namespace backlinedsp::ui
{
struct FaderTestAccess
{
    template <class Control> static FaderGrip& grip(Control& c)
    {
        return c.grip_;
    }
    /// Tipo e índice de la fuente de un evento (por defecto, los de `e.source`).
    template <class Control> static std::function<std::pair<int, int>(const juce::MouseEvent&)>& pointerIdOf(Control& c)
    {
        return c.grip_.pointerIdOf_;
    }
    /// ¿Sigue pulsado el puntero (tipo, índice)? (por defecto, consulta `Desktop::getMouseSources()`).
    template <class Control> static std::function<bool(int, int)>& isPointerPressed(Control& c)
    {
        return c.grip_.isPointerPressed_;
    }
};
} // namespace backlinedsp::ui
