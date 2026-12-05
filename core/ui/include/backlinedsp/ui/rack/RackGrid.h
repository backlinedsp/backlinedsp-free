#pragma once

// WS-075: disposición del Rack v2 (puntos 2 a 4). Lógica pura, sin JUCE: reparte
// el área del Rack entre las tiras de canal y la sección de salida, en una fila o en varias. Sin scroll horizontal
// salvo en Táctil (WS-146: una fila que se desplaza con la salida fija cuando no caben). La usan RackView, la galería y
// los tests, que la comparan con la tabla de anchos del ADR-0010 (anexo C).

#include "backlinedsp/ui/LayoutMetrics.h"

#include <vector>

namespace backlinedsp::ui
{
struct GridRect
{
    int x = 0, y = 0, w = 0, h = 0;
    [[nodiscard]] int right() const noexcept
    {
        return x + w;
    }
    [[nodiscard]] int bottom() const noexcept
    {
        return y + h;
    }
    friend bool operator==(const GridRect&, const GridRect&) = default;
};

struct RackGrid
{
    int rows = 1;
    int stripWidth = 0;    ///< ancho de la tira más estrecha
    int rowHeight = 0;     ///< alto de cada fila de tiras
    int clientHeight = 0;  ///< `Hc` efectivo que se pasa a `layoutStrip`: `rowHeight + wc`
    int contentHeight = 0; ///< alto del contenido; mayor que el área sólo con scroll vertical
    int outputWidth = 0;   ///< `outWidth` de la sección de salida
    bool scrollVertical = false;
    bool belowMinWidth =
        false; ///< ni con una tira por fila se llega a `stripMinWidth` (ventana más estrecha que el mínimo)
    /// WS-146 (sólo Táctil): una única fila que se desplaza en horizontal; la salida queda fija a la derecha, fuera del
    /// contenido desplazable (`output` en coordenadas del área completa).
    bool scrollHorizontal = false;
    int contentWidth = 0;         ///< ancho del contenido desplazable (tiras + márgenes); 0 si no hay desplazamiento
    std::vector<GridRect> strips; ///< una por tira, en orden
    GridRect output;              ///< sección de salida (última fila, a la derecha)
};

/// WS-146: recorrido mínimo del fader (px) por debajo del cual, en Táctil, se prefiere una fila con desplazamiento
/// horizontal a partir en varias filas.
inline constexpr int kTouchMinFaderTravel = 120;
/// WS-146: separación mínima entre los botones M/S/B de una tira estrecha (px).
inline constexpr int kNarrowButtonGap = 8;

/// WS-146: ancho mínimo de una tira Táctil: tres botones M/S/B de objetivo táctil completo (`ctl`) con
/// `kNarrowButtonGap` entre ellos y `stripPad` a cada lado (200 px en Táctil).
[[nodiscard]] int touchStripMinWidth(const LayoutMetrics& m) noexcept;

/// Separación entre M/S/B de una tira de ancho interior `inner`: la de la densidad si caben con ella, y si no la que
/// sobre (entre `kNarrowButtonGap` y esa). Normal y Táctil con `stripMinWidth` no cambian.
[[nodiscard]] int buttonGapFor(const LayoutMetrics& m, int inner) noexcept;

/// Alto mínimo de una fila de tiras: cromo de la tira + fader mínimo + una tarjeta compacta + el pie con la ruta de
/// salida (WS-205).
[[nodiscard]] int minRowHeight(const LayoutMetrics& m) noexcept;

/// Reparte `width` x `height` (el área del Rack, entre las barras) entre `strips` tiras y la sección de salida con
/// `outputs` medidores (como mucho 8 se dibujan).
///  - Una fila si el ancho de tira `floor((W - 2*margin - n*gap - outWidth)/n)` llega a `stripMinWidth`; si no, 2, 3...
///    filas con las tiras repartidas lo más parejo posible y la salida en la última.
///  - Alrededor van `margin` a los lados y `gap` arriba y abajo; entre tiras, `gap`.
///  - Si ni con la altura mínima de fila caben las filas, hay scroll vertical (sólo con muchos canales).
///  - `touch` (WS-146): el mínimo de la tira baja a `touchStripMinWidth` y, si ni así caben en una fila y partir en
///  filas
///    deja el recorrido del fader por debajo de `kTouchMinFaderTravel`, una sola fila con desplazamiento horizontal
///    (`scrollHorizontal`) y la salida fija a la derecha. Con `touch = false` el reparto es el de siempre.
[[nodiscard]] RackGrid layoutRackGrid(const LayoutMetrics& m, int width, int height, int strips, int outputs,
                                      bool touch = false);
} // namespace backlinedsp::ui
