#pragma once

// Cadencia de las capturas de miniatura de los editores (WS-086 b, ADR-0009 decisión 2). Lógica pura sobre el reloj de
// main que se le pase (AudioHostOptions::clock: los tests lo avanzan a mano). No captura nada: dice cuándo toca.
//  - Al pasar a visible: una captura a los 800 ms y otra a los 3 s; después, una cada 15 s mientras siga visible.
//  - Como mucho 6 capturas por minuto y editor, contando todas (cadencia, la de antes de ocultar o cerrar y refresh).
//  - Ninguna durante un gesto de parámetro: los gestos abiertos de clientes (param.gesture) y, del plugin, los cambios
//    con gestureActive, que cuentan como gesto durante 500 ms tras el último. La captura queda pendiente, no se pierde.
//  - Si una captura bloquea main más de 40 ms (B-CA4), la periódica de ese editor pasa a 60 s.
// No es API pública.

#include "backlinedsp/Ids.h"
#include "backlinedsp/params/ParamTypes.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace backlinedsp::plugins_detail
{
/// Retardo de la primera captura tras mostrar el editor (la primera imagen estable llegó a los 253-642 ms).
inline constexpr int kThumbnailFirstCaptureMs = 800;
/// Retardo de la segunda captura tras mostrarlo.
inline constexpr int kThumbnailSecondCaptureMs = 3000;
/// Periodo de captura con el editor visible.
inline constexpr int kThumbnailPeriodMs = 15000;
/// Periodo para un editor cuya captura pasó de kThumbnailSlowCaptureMs.
inline constexpr int kThumbnailSlowPeriodMs = 60000;
/// Tope de capturas por editor en cada ventana de kThumbnailRateWindowMs.
inline constexpr int kThumbnailMaxPerWindow = 6;
inline constexpr int kThumbnailRateWindowMs = 60000;
/// Tras el último cambio de un plugin con gesto abierto, durante cuánto se sigue considerando que hay gesto.
inline constexpr int kThumbnailPluginGestureHoldMs = 500;
/// Un gesto de cliente sin `end` (cliente caído) deja de bloquear las capturas tras este tiempo.
inline constexpr int kThumbnailClientGestureTimeoutMs = 10000;
/// Captura que bloquea main más de esto (B-CA4: 40 ms como mucho).
inline constexpr double kThumbnailSlowCaptureMs = 40.0;

/// Motivo de una captura (logs, tests y diagnóstico). @thread any @owner valor @blocking rt
enum class CaptureReason : std::uint8_t
{
    AfterShow,  ///< 800 ms o 3 s después de mostrarse
    Periodic,   ///< cada 15 s visible
    BeforeHide, ///< justo antes de ocultar o cerrar, aún visible
    Refresh     ///< plugin.thumbnail con refresh
};

/// Texto de CaptureReason. @thread any @owner valor @blocking rt
const char* toString(CaptureReason reason) noexcept;

/// @thread main @owner AudioHost @blocking no
class ThumbnailScheduler
{
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    /// El editor de `plugin` acaba de pasar a visible (si ya lo estaba, no cambia nada).
    void shown(PluginId plugin, TimePoint now);

    /// Oculto o cerrado: sin cadencia hasta que vuelva a mostrarse. Conserva el historial del tope por minuto.
    void hidden(PluginId plugin);

    /// La instancia se retiró: olvida todo (también gestos).
    void forget(PluginId plugin);

    /// Gesto de un cliente sobre un parámetro (param.gesture).
    void clientGesture(PluginId plugin, ParamId param, GesturePhase phase, TimePoint now);

    /// El plugin publicó un cambio con gestureActive (su propio editor o un cliente arrastrando).
    void pluginGesture(PluginId plugin, TimePoint now);

    /// ¿Hay un gesto en curso sobre `plugin`?
    [[nodiscard]] bool gesturing(PluginId plugin, TimePoint now) const;

    /// ¿Cabe otra captura de `plugin` en el tope por minuto?
    [[nodiscard]] bool allowed(PluginId plugin, TimePoint now) const;

    /// Capturas de cadencia que tocan ya: visibles, vencidas, sin gesto y dentro del tope.
    [[nodiscard]] std::vector<std::pair<PluginId, CaptureReason>> due(TimePoint now) const;

    /// Se hizo una captura de `plugin` (cualquier motivo): cuenta para el tope y, si era de cadencia, avanza a la
    /// siguiente. `mainMs` = lo que bloqueó main (si pasa de kThumbnailSlowCaptureMs, la periódica se espacia).
    void captured(PluginId plugin, CaptureReason reason, TimePoint now, double mainMs);

    /// Tocaba capturar pero la ventana no era capturable (p. ej. minimizada): se reintenta más tarde.
    void deferred(PluginId plugin, TimePoint now);

    /// Próxima captura de cadencia (tests); nullopt si no está visible. @thread main @owner valor @blocking no
    [[nodiscard]] std::optional<TimePoint> nextDue(PluginId plugin) const;

    /// Capturas contadas en la ventana del tope (tests). @thread main @owner valor @blocking no
    [[nodiscard]] int capturesInWindow(PluginId plugin, TimePoint now) const;

private:
    struct Editor
    {
        bool visible = false;
        int stage = 0; ///< 0: la de 800 ms; 1: la de 3 s; 2: periódica
        TimePoint shownAt{};
        TimePoint next{};
        bool slow = false;
        std::deque<TimePoint> recent;
        std::map<std::uint32_t, TimePoint> clientGestures; ///< parámetro -> begin
        TimePoint pluginGestureUntil{};
    };

    Editor* find(PluginId plugin);
    const Editor* find(PluginId plugin) const;

    std::map<std::uint32_t, Editor> editors_;
};
} // namespace backlinedsp::plugins_detail
