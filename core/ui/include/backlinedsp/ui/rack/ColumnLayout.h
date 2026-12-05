#pragma once

// WS-143: reparto vertical de una tira del Rack (hallazgos H6 y H12 de la
// auditoría v3). Lógica pura, sin JUCE. El presupuesto de la zona de tarjetas `Z` (StripLayout) sigue decidiendo
// cuántas tarjetas caben y en qué forma; lo que esas tarjetas, los envíos y «Añadir plugin» no usan de `Z` pasa al
// fader y a los medidores, de modo que no queda un hueco muerto entre la lista y los medidores y el fader tiene más
// recorrido. La altura total de la tira no cambia: `zona + fader` es la misma suma de antes.

#include "backlinedsp/ui/LayoutMetrics.h"

#include <array>
#include <span>

namespace backlinedsp::ui
{
/// Marcas de escala de los medidores, en dB (la de 0 dBFS va más larga).
inline constexpr std::array<float, 5> kMeterMarksDb{0.0f, -6.0f, -12.0f, -24.0f, -48.0f};
/// Alto mínimo del pozo del medidor (px) a partir del cual se dibujan las marcas; por debajo estorban.
inline constexpr int kMeterMarksMinWellPx = 90;

/// Alto que ocupa el contenido de la zona de una tira: tarjetas (`cardsUsed`, con «+N» incluido), fila de envíos y zona
/// «Añadir plugin», con un `cardGap` entre cada bloque presente. Mismo orden y huecos que `ChannelColumn::layoutParts`.
[[nodiscard]] int zoneContentHeight(const LayoutMetrics& m, int cardsUsed, bool sends, bool add) noexcept;

/// WS-205: alto del pie de la tira con `rows` filas (la ruta «→ Sal 1-2» y, si hay envíos a buses, la de envíos):
/// cada fila mide `cardCompact` y lleva un hueco `cardGap` encima. 0 filas (canal inactivo) = 0.
[[nodiscard]] int stripFooterHeight(const LayoutMetrics& m, int rows) noexcept;

struct ColumnSplit
{
    int content = 0; ///< alto que usa la zona (≤ presupuesto)
    int spare = 0;   ///< lo que sobra del presupuesto y pasa al fader
    int fader = 0;   ///< `F' = F + sobrante`
};
/// Reparto de una tira: del presupuesto `zoneBudget` (`Z`) la zona usa `content`; el sobrante se suma al fader `fader`
/// (`F`). Si el contenido pasa del presupuesto (no debería) el sobrante es 0 y el fader no cambia.
[[nodiscard]] ColumnSplit splitColumnHeight(int zoneBudget, int content, int fader) noexcept;

struct RowSplit
{
    int listZone = 0; ///< alto único de la zona de lista (tarjetas, envíos, «Añadir») de todas las tiras de la fila
    int fader = 0;    ///< alto único del fader (`F'`) de todas las tiras de la fila
};
/// Reparto por fila (decisión del proyecto, 2026-11-11): todas las tiras de una fila comparten zona de lista y fader, y
/// el tamaño lo marca la tira con más contenido arriba (`contents`, uno por tira). Las demás dejan hueco bajo su lista.
/// La zona nunca pasa del presupuesto `zoneBudget` y `listZone + fader = zoneBudget + faderBase`. Sin tiras, zona 0.
[[nodiscard]] RowSplit splitRowHeights(int zoneBudget, int faderBase, std::span<const int> contents) noexcept;
} // namespace backlinedsp::ui
