#pragma once

// WS-128: lógica pura (sin JUCE) para que ninguna capa de la app quede debajo de un editor nativo.
//  1. `keepOutOf`: un aviso se aparta del hueco del editor acoplado (sube hasta quedar sobre él).
//  2. `planFloatCover`: una capa que cubre (Ajustes, paleta, emparejado, diálogo) oculta las ventanas flotantes cuyo
//     rectángulo la solapa y restaura las que ya no la solapan o cuando se cierra.
//  3. WS-179 (b), F4: `planFloatAvoid`: una flotante no puede quedar sobre PÁNICO, SHOW ni los botones de cue de la
//  barra
//     (zonas protegidas): se recoloca la ventana al sitio libre más cercano dentro de su pantalla.
// Todo en el mismo sistema de coordenadas (el de quien llama).

#include "backlinedsp/ui/rack/ChainLogic.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace backlinedsp::ui
{
/// Dos rectángulos se solapan si comparten área (tocarse por el borde no cuenta). Uno vacío no solapa con nada.
[[nodiscard]] bool rectsOverlap(const IRect& a, const IRect& b) noexcept;

/// `box` movido hacia arriba hasta quedar `margin` px por encima de `forbidden` si lo solapa; si no, igual. Nunca sube
/// de `minY`: si no cabe, queda en `minY` (y puede seguir solapando).
[[nodiscard]] IRect keepOutOf(const IRect& box, const IRect& forbidden, int margin, int minY) noexcept;

struct FloatWindow
{
    std::uint32_t id = 0;
    IRect bounds;
};

struct FloatCoverPlan
{
    std::vector<std::uint32_t> hide; ///< visibles que solapan la capa: `editor.hide`
    std::vector<std::uint32_t> show; ///< ocultas por la capa que ya no la solapan (o la capa se cerró): `editor.show`
};

/// `layer`: rectángulo de la capa que cubre (`nullopt` = ninguna). `visible`: flotantes a la vista ahora. `hidden`:
/// flotantes que ocultó esta lógica antes, con los bounds que tenían al ocultarlas.
[[nodiscard]] FloatCoverPlan planFloatCover(const std::optional<IRect>& layer, const std::vector<FloatWindow>& visible,
                                            const std::vector<FloatWindow>& hidden);

/// WS-179 (b), ronda 4: el HECHO. Ids de las `boxes` (cajas publicadas por el motor de ventanas a la vista) que solapan
/// alguna de las `zones` protegidas. No depende de qué remedio se haya intentado ni de si el motor obedeció.
[[nodiscard]] std::vector<std::uint32_t> overlapState(const std::vector<FloatWindow>& boxes,
                                                      const std::vector<IRect>& zones);

struct FloatAvoidPlan
{
    IRect bounds;         ///< dónde debe quedar la ventana (igual que la entrada si no solapaba)
    bool moved = false;   ///< `bounds` difiere de la entrada
    bool resolved = true; ///< false: no hay sitio libre en la pantalla; `bounds` es el de menos solape
};

/// Recoloca `window` para que no solape ninguna de las zonas `protectedZones`, dentro de `area` (la pantalla), con
/// `margin` px de holgura. Elige el candidato libre de menor desplazamiento: bajo, sobre, a la derecha o a la izquierda
/// de cada zona (o de todas juntas). Con `window` de tamaño desconocido (`w` o `h` <= 0, la ventana se abre a su tamaño
/// natural) se supone el caso peor, que ocupe hasta el borde de la pantalla, y sólo se prueban sitios por debajo o a la
/// derecha de las zonas, desde donde crecer no puede taparlas; el tamaño sigue siendo desconocido en `bounds`.
[[nodiscard]] FloatAvoidPlan planFloatAvoid(const IRect& window, const std::vector<IRect>& protectedZones,
                                            const IRect& area, int margin);
} // namespace backlinedsp::ui
