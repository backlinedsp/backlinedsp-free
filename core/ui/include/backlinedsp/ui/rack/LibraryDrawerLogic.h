#pragma once

// WS-078: biblioteca de plugins como cajón lateral. Lógica pura, sin JUCE: ancho del cajón, reparto de los chips de
// filtro (desbordamiento a «Filtros (n)»), botones «Añadir a» por canal, cálculo de «excede» y la descripción del
// arrastre que la biblioteca ofrece a las tiras.

#include "backlinedsp/ui/rack/KeyParamsLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <span>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Duración de la transición de entrada y salida del cajón (0 con «Reducir movimiento»).
inline constexpr int kDrawerTransitionMs = 120;

/// Ancho del cajón dentro de una ventana de `hostWidth` px: 40 % de W entre 360 y 480 (Normal y Compacto); 45 % entre
/// 400 y 560 (Táctil). Nunca más que la ventana.
[[nodiscard]] int libraryDrawerWidth(int hostWidth, bool touch) noexcept;

/// Cuántos filtros hay activos (formato, fabricante, categoría, favoritos, recientes y tope de latencia). La búsqueda y
/// el orden no cuentan.
[[nodiscard]] int activeFilterCount(const LibraryFilter& filter) noexcept;
/// «Filtros» sin filtros activos; «Filtros (n)» con n activos. UTF-8.
[[nodiscard]] std::string filtersButtonText(int activeFilters);

/// Cuántos chips (de los anchos dados, en orden de prioridad) caben en una fila de `available` px junto al botón
/// «Filtros (n)» de `moreWidth` px, con `gap` entre elementos. Siempre cabe como mínimo el botón; los chips que no
/// caben quedan para el panel de filtros.
[[nodiscard]] int filterChipsThatFit(std::span<const int> widths, int available, int gap, int moreWidth) noexcept;

/// Un canal al que se puede añadir desde la vista previa: «1 · Voz» (sólo «1» si no tiene nombre). UTF-8.
struct AddTarget
{
    ChannelId channel;
    std::string label;
    bool editable = true; ///< cadena lineal: las de routing libre se editan en la vista Cadena
};
[[nodiscard]] std::vector<AddTarget> addTargets(const RackState& state);

/// ¿La latencia del plugin, ella sola, supera el presupuesto? (misma regla que WS-048: a la décima de ms que se
/// enseña).
[[nodiscard]] bool latencyExceedsBudget(const PluginDescription& plugin, float budgetMs) noexcept;

/// Texto de la línea de meta de la tarjeta de biblioteca: «Fabricante · Familia». Sin fabricante, sólo la familia.
/// UTF-8.
[[nodiscard]] std::string libraryCardMeta(const PluginDescription& plugin);

/// Chips de «parámetros clave» de la vista previa (WS-074). Con el plugin ya cargado en el rack, sus parámetros dan los
/// nombres (perfil del usuario o heurística); sin él sólo se conoce el perfil guardado (ids, sin nombres); sin perfil
/// no hay chips y la vista previa dice «sin perfil».
struct KeyChips
{
    enum class Source
    {
        None,     ///< sin perfil: los parámetros clave se eligen al cargarlo
        Profile,  ///< perfil guardado por el usuario
        Heuristic ///< heurística sobre los parámetros de una instancia cargada
    };
    Source source = Source::None;
    std::vector<std::string> labels; ///< UTF-8, a lo sumo `kMaxKeyParams`
};
[[nodiscard]] KeyChips previewKeyChips(const LibraryPrefs& prefs, const PluginKey& key,
                                       const std::vector<ParamView>* loaded);

/// Qué lleva el arrastre que sale de la biblioteca (para decidir en la tira sin consultar el catálogo).
struct LibraryDragInfo
{
    PluginRef ref;
    int latencySamples48k = -1; ///< -1 = sin medir
};
} // namespace backlinedsp::ui
