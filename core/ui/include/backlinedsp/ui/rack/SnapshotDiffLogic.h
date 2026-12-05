#pragma once

// WS-081: diferencias entre el estado vivo y los valores de un snapshot ("qué cambiará" antes del recall, "cambios
// desde el recall" sobre el snapshot activo) y las marcas de la vista previa en el Rack. Lógica pura, sin JUCE y sin
// motor: solo lee un RackState (los canales con sus nombres, `live` y `SnapshotView::values`).

#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Tolerancias: por debajo no se considera cambio (ruido de coma flotante, redondeos del plugin).
inline constexpr float kDiffGainToleranceDb = 0.05f;         ///< trim y niveles de envío
inline constexpr float kDiffParamToleranceFraction = 0.005f; ///< 0,5 % del rango en un parámetro continuo

/// Tolerancia de un parámetro normalizado: medio paso en uno discreto (dos valores a menos de medio paso son el mismo
/// paso), 0,5 % del rango en uno continuo.
[[nodiscard]] float paramTolerance(int steps) noexcept;

enum class DiffKind : std::uint8_t
{
    Mute,   ///< canal: mute distinto
    Trim,   ///< canal: ganancia distinta
    Bypass, ///< plugin: bypass distinto
    Params, ///< plugin: uno o más parámetros distintos
    Send,   ///< envío: nivel o mute distintos
    Missing ///< el snapshot referencia algo que ya no existe en la sesión
};

/// Un cambio ya resumido: `chip` es el texto corto ("mute", "trim +2.0 dB", "3 parametros"); `details` el detalle por
/// elemento para "Mostrar todo".
struct DiffItem
{
    DiffKind kind = DiffKind::Mute;
    PluginId plugin;     ///< Bypass, Params y Missing (de plugin)
    NodeId send;         ///< Send y Missing (de envío)
    ChannelId channel;   ///< Mute, Trim y Missing (de canal)
    std::string subject; ///< nombre del plugin o del envío ("EQ voz", "-> Bus FX"); vacío en Mute/Trim
    std::string chip;
    std::vector<std::string> details;
    int changes = 1; ///< cuántos cambios individuales cuenta (varios parámetros = varios)

    friend bool operator==(const DiffItem&, const DiffItem&) = default;
};

struct ChannelDiff
{
    ChannelId channel;
    int position = 0; ///< desde 1, como en la lista
    std::string name;
    std::vector<DiffItem> items;

    friend bool operator==(const ChannelDiff&, const ChannelDiff&) = default;
};

struct SnapshotDiff
{
    std::vector<ChannelDiff> channels; ///< solo canales con cambios, en el orden de la sesión
    std::vector<DiffItem> missing;     ///< plugins, canales o envíos del snapshot que ya no existen
    int total = 0;                     ///< cambios individuales (suma de DiffItem::changes), con los ausentes
    int mutes = 0, trims = 0, bypasses = 0, params = 0, sends = 0, absent = 0;

    [[nodiscard]] bool empty() const noexcept
    {
        return total == 0;
    }
    friend bool operator==(const SnapshotDiff&, const SnapshotDiff&) = default;
};

/// Qué cambiaría al aplicar `target` sobre `state.live`. Solo se compara lo que `target` guarda. El orden es el de la
/// sesión (canales, y dentro de cada uno mute, trim, plugins de la cadena, envíos). Un mismo estado da `empty()`.
[[nodiscard]] SnapshotDiff diffSnapshot(const RackState& state, const SnapshotValues& target);

/// Diff del snapshot en `index` (-1 o fuera de rango = vacío).
[[nodiscard]] SnapshotDiff diffAgainstSnapshot(const RackState& state, int index);

/// Texto del botón Recall: "Recall" sin cambios o "Recall (12 cambios)" / "Recall (1 cambio)".
[[nodiscard]] std::string recallButtonText(int changes);
/// "1 cambio" / "N cambios".
[[nodiscard]] std::string changesText(int changes);
/// Índice del snapshot siguiente al activo (o `delta` más allá); -1 si no hay.
[[nodiscard]] int neighbourSnapshotIndex(const RackState& state, int delta) noexcept;

/// Marcas de la vista previa: qué elementos del Rack cambiarían. Sin texto: la vista pinta un punto ámbar.
struct PreviewMarks
{
    bool any = false;
    std::vector<ChannelId> trim;   ///< canales cuyo trim cambia
    std::vector<ChannelId> mute;   ///< canales cuyo mute cambia
    std::vector<PluginId> slots;   ///< plugins cuyo bypass o parámetros cambian
    std::vector<ChannelId> sends;  ///< canales con algún envío que cambia
    std::vector<ChannelId> header; ///< canales con cualquier cambio (cabecera)
};
[[nodiscard]] PreviewMarks previewMarks(const SnapshotDiff& diff);

/// Una chip de la lista "Qué cambiará": el tipo (la vista elige el icono) y el texto ("mute", "trim +2.0 dB",
/// "3 parámetros", "1 envío"). Los envíos de un canal se juntan en una sola chip.
struct DiffChip
{
    DiffKind kind = DiffKind::Mute;
    std::string text;
    friend bool operator==(const DiffChip&, const DiffChip&) = default;
};
[[nodiscard]] std::vector<DiffChip> chipsOf(const ChannelDiff& channel);
/// Solo los textos de `chipsOf`.
[[nodiscard]] std::vector<std::string> chipTexts(const ChannelDiff& channel);
} // namespace backlinedsp::ui
