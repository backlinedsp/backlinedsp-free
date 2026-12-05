#pragma once

// WS-073: lógica pura (sin JUCE) que alimenta la tarjeta de plugin y su mini-panel desde datos reales (`SlotView`,
// `PluginDetail`). La parte JUCE (PluginCardView, MiniPanelView, CardZone) sólo pinta lo que éstas deciden.

#include "backlinedsp/Ids.h"
#include "backlinedsp/plugins/PluginTypes.h"
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/rack/PluginDetail.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace backlinedsp::ui
{
/// Estado de la tarjeta. El de «Cargando o reiniciando» suena en seco.
enum class CardState
{
    Active,    ///< `instance: ready`, sin bypass
    Bypass,    ///< `bypass: true`
    Loading,   ///< `instance: loading`
    Failed,    ///< `loadFailed`, `layoutUnsupported`, `formatUnavailable`, `notInCatalog` o `missing`
    Sanitized, ///< `nonFiniteBlocks` sube: salida silenciada (NaN)
    Inactive   ///< `instance: none` (límite de edición o canal inactivo)
};

/// Estado de una tarjeta. Precedencia: Inactive, Failed, Loading, Sanitized, Bypass, Active. `sanitizedNow` lo decide
/// `SanitizeTracker` (el contador sube; no basta con que sea mayor que 0).
[[nodiscard]] CardState cardStateOf(const SlotView& slot, bool sanitizedNow);
/// Motivo corto (UTF-8) del fallo o de «inactivo»; vacío = el predeterminado de la tarjeta.
[[nodiscard]] std::string cardReasonOf(const SlotView& slot);
/// Latencia que enseña la tarjeta en ms; < 0 = no se enseña (sin instancia lista o no activa).
[[nodiscard]] double cardLatencyOf(const SlotView& slot) noexcept;
/// Familia por la categoría del catálogo (unida por formato + uid); sin catálogo, por el nombre.
[[nodiscard]] PluginFamily cardFamilyOf(const SlotView& slot, std::span<const PluginDescription> catalog);

/// `nonFiniteBlocks` es un contador que sólo sube. La tarjeta pasa a «saneada» cuando sube respecto de lo último visto
/// y vuelve a su estado `holdMs` después. La primera vez que se ve un plugin no cuenta (el contador puede venir de
/// antes de abrir la UI).
class SanitizeTracker
{
public:
    static constexpr std::int64_t kHoldMs = 4000;
    /// Registra el valor visto y dice si la tarjeta está saneada ahora.
    bool update(PluginId plugin, int nonFiniteBlocks, std::int64_t nowMs);
    [[nodiscard]] bool active(PluginId plugin, std::int64_t nowMs) const;
    /// Hay alguna tarjeta saneada pendiente de expirar (para seguir con el temporizador).
    [[nodiscard]] bool anyActive(std::int64_t nowMs) const;
    void forget(PluginId plugin);
    void clear() noexcept
    {
        entries_.clear();
    }

private:
    struct Entry
    {
        int lastCount = 0;
        std::int64_t untilMs = 0;
    };
    std::unordered_map<std::uint32_t, Entry> entries_;
};

/// Los parámetros del mini-panel: los de `keyIds` (en ese orden) que existen en `detail`, no están ocultos y se pueden
/// operar, hasta `k` (2..8). Pura.
[[nodiscard]] std::vector<ParamView> miniPanelParams(const PluginDetail& detail, const std::vector<ParamId>& keyIds,
                                                     int k);
/// Nombre para mostrar de un parámetro: sin el grupo («Banda 1|Ganancia» -> «Ganancia»).
[[nodiscard]] std::string paramDisplayName(const std::string& name);
/// Pan y balance nacen del centro.
[[nodiscard]] bool paramIsBipolar(const ParamView& param);
} // namespace backlinedsp::ui
