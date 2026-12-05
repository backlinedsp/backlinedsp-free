#pragma once

// Pantalla del escritorio tal como la ve el host de editores (WS-063) y proveedor inyectable (WS-068 a): permite a los
// tests de motor y de UI colocar las ventanas de editor en pantallas virtuales fuera del escritorio real.

#include <functional>
#include <vector>

namespace backlinedsp
{
/// Una pantalla del escritorio, en píxeles lógicos. Es el orden de `juce::Desktop::getDisplays()`: el índice es el
/// `display` del protocolo. @thread main @owner valor @blocking no
struct EditorDisplay
{
    int x = 0; ///< área total
    int y = 0;
    int width = 0;
    int height = 0;
    int userX = 0; ///< área útil (sin barra de tareas ni menú)
    int userY = 0;
    int userWidth = 0;
    int userHeight = 0;
    double scale = 1.0; ///< píxeles físicos / lógicos
    bool primary = false;
};

/// Lista de pantallas. Vacía (sin función) = las reales. @thread main @owner copia @blocking no
using EditorDisplayProvider = std::function<std::vector<EditorDisplay>()>;
} // namespace backlinedsp
