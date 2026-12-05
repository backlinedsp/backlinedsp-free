#pragma once

// WS-085: tamaño mínimo de la ventana principal y recuperación de su posición. Lógica pura (sin JUCE, sin ventanas):
// AppRoot le pasa las áreas útiles de los monitores (sin barra de tareas) y aplica el resultado a la ventana.

#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <vector>

namespace backlinedsp::ui
{
struct WindowSize
{
    int width = 0;
    int height = 0;
    friend bool operator==(const WindowSize&, const WindowSize&) = default;
};

/// Rectángulo en píxeles de escritorio (área útil de un monitor o ventana).
struct WindowRect
{
    int x = 0, y = 0, width = 0, height = 0;
    friend bool operator==(const WindowRect&, const WindowRect&) = default;
    [[nodiscard]] int right() const noexcept
    {
        return x + width;
    }
    [[nodiscard]] int bottom() const noexcept
    {
        return y + height;
    }
};

inline constexpr WindowSize kDefaultWindowSize{1280, 760};

/// Mínimo de ventana por densidad: 1024x640 en Compacto y Normal, 1180x720 en Táctil. Pura.
[[nodiscard]] WindowSize minimumWindowSize(Density density) noexcept;

/// Mínimo efectivo en un monitor: el de la densidad, recortado al área útil si ésta es menor (1366x768 con barra de
/// tareas deja ~1366x728; en pantallas aún menores la ventana cabe antes que respetar el mínimo). Pura.
[[nodiscard]] WindowSize effectiveMinimum(Density density, WindowRect usableArea, int requiredWidth = 0) noexcept;

/// WS-253 (ronda 6, N10): el mínimo de la ventana cuando la barra superior pide `requiredWidth` px de ventana (lo mide
/// `minimumWindowSizeFor` en RackBars con `planTopBar`: depende de la letra). Nunca baja del de la densidad: con letra
/// normal y grande no cambia nada. Pura.
[[nodiscard]] WindowSize minimumWindowSize(Density density, int requiredWidth) noexcept;

/// Dónde abrir la ventana. `saved` es lo guardado en `ui-prefs.json` (si lo hay); `areas` son las áreas útiles de los
/// monitores conectados, la primera es la principal. Reglas:
///  - sin monitores conocidos devuelve el tamaño por defecto en (0,0);
///  - sin posición guardada, o si ésta ya no es visible (monitor desconectado: menos de 120x48 px de la ventana dentro
///    de algún monitor), se centra en el monitor principal;
///  - el tamaño nunca baja del mínimo de la densidad (y de `requiredWidth` si se da: una ventana guardada más estrecha
///    que el mínimo de la letra se abre a ese mínimo) ni supera el área útil del monitor elegido (si el área es menor
///    que el mínimo, manda el área: la ventana cabe antes que respetar el mínimo);
///  - la ventana se desplaza lo justo para quedar entera dentro del área útil. Pura.
[[nodiscard]] WindowRect placeWindow(const std::optional<SavedWindow>& saved, const std::vector<WindowRect>& areas,
                                     Density density, int requiredWidth = 0) noexcept;

/// Cuánto de `window` cae dentro de `area` (ancho x alto de la intersección). Pura.
[[nodiscard]] WindowSize overlapSize(WindowRect window, WindowRect area) noexcept;
} // namespace backlinedsp::ui
