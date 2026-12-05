#pragma once

// WS-154: lógica pura (sin JUCE) de la burbuja de ayuda. Dónde se coloca respecto al control, sin salirse de la ventana
// y sin quedar debajo del hueco de un editor de plugin acoplado (WS-128: el editor nativo siempre se pinta encima).
// Todo en el mismo sistema de coordenadas (el de quien llama).

#include "backlinedsp/ui/rack/ChainLogic.h"

#include <vector>

namespace backlinedsp::ui
{
/// Dónde va una burbuja de tamaño `w` x `h` para el control `anchor`: debajo de él; si no cabe, encima; si no, a la
/// derecha o a la izquierda. Nunca solapa `anchor` ni ninguno de `avoid` (el hueco del editor acoplado, la franja de
/// aviso del modo ayuda) si hay alguna posición que lo consiga, y siempre queda dentro de `bounds` salvo que `bounds`
/// sea más pequeño que la burbuja. `gap` = separación con el control.
[[nodiscard]] IRect placeHelpBubble(const IRect& anchor, int w, int h, const IRect& bounds,
                                    const std::vector<IRect>& avoid, int gap) noexcept;
} // namespace backlinedsp::ui
