#pragma once

// WS-073: disposición de la zona de tarjetas de una tira (ADR-0010, anexos C y F).
// Lógica pura, sin JUCE: la usan CardZone, la galería y los tests, que la comparan con la tabla de topes del anexo C.
// Todo redondea con r(x) = floor(x + 0,5).

#include "backlinedsp/ui/LayoutMetrics.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace backlinedsp::ui
{
/// Forma de una tarjeta: dos líneas (`cardFull`) o una (`cardCompact`).
enum class CardForm : std::uint8_t
{
    Full,
    Compact
};

/// Un elemento de la tira (plugin o envío), en orden de cadena.
struct StripItem
{
    bool pinned = false; ///< fijado: se ve siempre que quepa
};

struct StripLayoutInput
{
    int clientHeight = 0; ///< `Hc`: alto de cliente de la ventana
    int cardWidth = 0; ///< ancho de la columna de tarjetas (el de la tarjeta y el mini-panel); la tabla del ADR lo toma
                       ///< = ancho de tira
    std::span<const StripItem> items;
    std::optional<int> openIndex; ///< tarjeta con el mini-panel abierto
    int profileParams = 4;        ///< parámetros clave del perfil (2..8; menos de 2 = el toque abre la pantalla)
    bool showMode = false;
    int reserve = 0; ///< WS-205: alto del pie de la tira (ruta y envíos), que sale del presupuesto `Z` de las tarjetas
};

struct StripLayout
{
    int fader = 0;                  ///< `F`
    int cardZone = 0;               ///< `Z` (menos `reserve`: lo que queda a las tarjetas)
    CardForm form = CardForm::Full; ///< de las tarjetas no abiertas (la abierta siempre va llena)
    std::vector<int> visible;       ///< índices visibles, en orden de cadena
    int hidden = 0;                 ///< N de «+N» (0 = sin «+N»)
    int panelParams = 0;            ///< `k`; 0 = no hay mini-panel y el toque abre la pantalla de plugin
    int panelColumns = 0;           ///< 1 o 2 (0 si no hay panel)
    int panelHeight = 0;            ///< alto real de `MiniPanel` con `k` y las columnas (0 si no hay panel)
    bool showMoreButton = false;    ///< «⋯» en la cabecera de la tarjeta (WS-180 b: ya no existe)
    bool showThumbnail = false;     ///< miniatura del editor en la tarjeta llena (WS-180 b: ya no se enseña)
    bool addTarget = false;         ///< queda hueco para la zona «Añadir»
    int usedHeight = 0;             ///< alto que ocupan tarjetas, panel y «+N» (con los huecos)
};

/// `F = clamp(r(0,25·(Hc − wc)), faderMin, faderMax)`.
[[nodiscard]] int faderHeight(const LayoutMetrics& m, int clientHeight) noexcept;
/// `Z = Hc − wc − sc − F`, nunca negativo.
[[nodiscard]] int cardZoneHeight(const LayoutMetrics& m, int clientHeight) noexcept;
/// `cap(h) = ⌊(Z + cardGap) / (h + cardGap)⌋`.
[[nodiscard]] int cardCapacity(const LayoutMetrics& m, int zone, CardForm form) noexcept;
/// Alto del mini-panel (borde de 1 px, relleno y filas); igual que `MiniPanel::heightFor`.
[[nodiscard]] int miniPanelHeight(const LayoutMetrics& m, int params, int columns) noexcept;
/// 1 o 2 columnas para un panel de `panelWidth` px (igual que `MiniPanel::columnsFor`).
[[nodiscard]] int miniPanelColumns(const LayoutMetrics& m, int panelWidth) noexcept;
/// Si «⋯» y la miniatura del editor caben en la cabecera de una tarjeta llena de `cardWidth` px. Desde WS-180 (b) el
/// módulo de plugin no lleva ninguno de los dos: siempre `false`, y el mini-panel enseña su propio «⋯».
struct CardHeaderFit
{
    bool more = false;
    bool thumbnail = false;
};
[[nodiscard]] CardHeaderFit cardHeaderFit(const LayoutMetrics& m, int cardWidth) noexcept;

/// Algoritmo de una tira. Estable: no mira el estado de los plugins, sólo cuántos hay, cuáles están fijados y
/// cuál está abierto.
[[nodiscard]] StripLayout layoutStrip(const LayoutMetrics& m, const StripLayoutInput& input);
} // namespace backlinedsp::ui
