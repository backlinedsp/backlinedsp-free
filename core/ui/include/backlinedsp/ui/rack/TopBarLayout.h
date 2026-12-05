#pragma once

// Reparto del ancho de la zona de título de la barra superior (WS-039 c): marca "BacklineDSP", nombre del show e
// insignia "MODO SHOW". Pura y sin JUCE: la barra mide los textos con sus fuentes y esta función decide qué cabe, de
// modo que nada se solape. La insignia manda: es el aviso de seguridad del modo SHOW y nunca se recorta ni se oculta;
// si falta sitio, primero se acorta su texto, luego desaparece el nombre y por último la marca.

namespace backlinedsp::ui
{
/// Un tramo horizontal dentro de la zona de título (x relativo a su borde izquierdo). width 0 = no se dibuja.
struct Span
{
    int x = 0;
    int width = 0;

    [[nodiscard]] constexpr int right() const noexcept
    {
        return x + width;
    }
    [[nodiscard]] constexpr bool empty() const noexcept
    {
        return width <= 0;
    }
    friend constexpr bool operator==(const Span&, const Span&) = default;
};

/// Texto de la insignia: del más largo al más corto.
enum class BadgeText
{
    Full,   ///< "MODO SHOW · bloqueado"
    Medium, ///< "MODO SHOW"
    Short   ///< "SHOW"
};

struct TopBarTitleInputs
{
    int areaWidth = 0;
    int gap = 8;           ///< separación mínima entre tramos
    bool showMode = false; ///< con false no hay insignia y el nombre ocupa todo el sobrante
    int brandWidth = 0;    ///< ancho medido de "● BacklineDSP"
    int nameWidth = 0;     ///< ancho medido del nombre completo ("Show: ...")
    int minNameWidth = 0;  ///< por debajo de esto el nombre no se dibuja (mejor ausente que ilegible)
    int badgeFull = 0;     ///< anchos medidos de los tres textos de la insignia
    int badgeMedium = 0;
    int badgeShort = 0;
};

struct TopBarTitleLayout
{
    Span brand;
    Span name;
    Span badge;
    BadgeText badgeText = BadgeText::Full;
};

/// Marca a la izquierda, nombre a continuación y la insignia pegada al borde derecho. Entre tramos visibles siempre
/// queda al menos `gap`; ninguno sale de [0, areaWidth]. Pura.
[[nodiscard]] TopBarTitleLayout layoutTopBarTitle(const TopBarTitleInputs& in) noexcept;
} // namespace backlinedsp::ui
