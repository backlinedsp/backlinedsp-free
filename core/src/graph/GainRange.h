#pragma once

// Rango de las ganancias de host en dB (fader/trim de canal y nivel de envío, también los de un snapshot): el fondo,
// que es silencio (WS-186), y el tope (WS-188). Lo usan el grafo (linearGain, en HostControls.h), el editor de sesión
// (rechaza las órdenes fuera de rango) y la lectura de sesiones (satura lo que ya estaba guardado). WS-211: también el
// rango de la ganancia de entrada y de salida de la cadena de un canal (ADR-0017), que no tiene suelo de silencio. No
// es API pública.

#include <algorithm>
#include <cmath>
#include <limits>

namespace backlinedsp::graph_detail
{
// --- WS-186 ---
/// Fondo de las ganancias de host en dB (fader/trim de canal y nivel de envío, también los de un snapshot): ese valor
/// y cualquiera menor son silencio, ganancia lineal 0, no 10^(-60/20) = 0,001. Es el mínimo del fader y de los envíos
/// que la interfaz y el remoto rotulan «−∞» (`ui::kMinDb` en core/ui/include/backlinedsp/ui/MeterScale.h,
/// `formatDbText` en DesignText.h, `formatDbValue` en remote-ui/src/lib/format.ts): si cambia allí, tiene que cambiar
/// aquí. La sesión y el protocolo siguen guardando y transmitiendo el valor en dB tal cual (-60 sigue siendo -60).
inline constexpr float kSilentGainDb = -60.0f;
// --- fin WS-186 ---

// --- WS-188 ---
/// Tope de las ganancias de host en dB: el máximo del fader y de los envíos de la interfaz (`ui::kMaxDb` en
/// core/ui/include/backlinedsp/ui/MeterScale.h; ProtocolRackSource recorta a él con `clampDb` antes de mandar
/// `channel.set`, `send.add`, `send.set` y `channel.addBus.sendFrom`) y del fader del remoto (`max = 6` en
/// remote-ui/src/components/VFader.svelte): si cambia allí, tiene que cambiar aquí. El editor de sesión rechaza una
/// orden por encima (isAcceptedGainDb); lo que llegue de una sesión o un snapshot ya guardados se satura a él al
/// cargar (saturateGainDb) y, como red de seguridad, en linearGain. Por abajo no hay tope: kSilentGainDb o menos es
/// silencio.
inline constexpr float kMaxGainDb = 6.0f;

// --- WS-164 ---
/// Tope de la ganancia de un envío con toma intermedia que sigue al fader (SendControl::followsChannel): su `gainDb` es
/// la suma del nivel del envío y del fader del canal, cada uno ya con su tope de kMaxGainDb, así que llega a lo mismo
/// que el camino clásico post (trim × envío): dos controles en serie. Sólo para esa suma; cualquier otro control de
/// host conserva kMaxGainDb. Lo aplica main al publicar (AudioGraphImpl), nunca el audio.
inline constexpr float kMaxCombinedGainDb = 2.0f * kMaxGainDb;
// --- fin WS-164 ---

/// ¿Acepta el editor de sesión este `gainDb` en una orden (`channel.set`, `send.add`, `send.set`,
/// `channel.addBus.sendFrom`)? Sí si es finito y no pasa de kMaxGainDb; NaN, +inf y -inf, no.
/// @thread any @blocking rt
[[nodiscard]] constexpr bool isAcceptedGainDb(float gainDb) noexcept
{
    return gainDb <= kMaxGainDb && gainDb >= -std::numeric_limits<float>::max();
}

/// `gainDb` guardado en una sesión o un snapshot, ya dentro de lo que acepta el editor.
struct SavedGain
{
    float value = 0.0f;
    bool saturated = false; ///< el valor guardado no se podía usar tal cual (se avisa al cargar)
};

/// Satura un `gainDb` leído de una sesión (un double del JSON) sin conversiones fuera de rango: un valor que en float
/// pasa de kMaxGainDb (+inf incluido) se queda en kMaxGainDb; uno que no cabe en un float finito por abajo (-inf
/// incluido) y NaN, en kSilentGainDb (silencio, que es lo que ya sonaba: WS-186); el resto, tal cual. Un valor que el
/// editor aceptaría por protocolo nunca se marca como saturado. @thread any @blocking rt
[[nodiscard]] constexpr SavedGain saturateGainDb(double gainDb) noexcept
{
    constexpr auto kFloatMax = static_cast<double>(std::numeric_limits<float>::max());
    if (gainDb >= -kFloatMax && gainDb <= kFloatMax)
    {
        const auto value = static_cast<float>(gainDb);
        return value <= kMaxGainDb ? SavedGain{value, false} : SavedGain{kMaxGainDb, true};
    }
    if (gainDb > kFloatMax)
        return {kMaxGainDb, true};
    return {kSilentGainDb, true}; // -inf, NaN o menos que el menor float finito
}
// --- fin WS-188 ---

// --- WS-211 (ADR-0017) ---
/// Rango de la ganancia de entrada (`inputGainDb`) de un canal (WS-215 retiró la de salida de la cadena), en
/// dB: por defecto 0 y SIN suelo de silencio (−24 dB son 0,063, no silencio; para callar está el mute). Es el rango de
/// la interfaz (`ui::kStageMinDb`/`ui::kStageMaxDb` en core/ui/include/backlinedsp/ui/MeterScale.h, WS-211 c) y del
/// remoto (remote-ui/src/lib/format.ts, WS-211 d): si cambia allí, tiene que cambiar aquí. WS-229 (b): el tope pasó de
/// +24 a +12 dB (decisión del proyecto); el 0 queda a dos tercios del recorrido. El remoto no enseña ni limita esta
/// ganancia (no hay constante allí).
inline constexpr float kStageGainMinDb = -24.0f;
inline constexpr float kStageGainMaxDb = 12.0f;

/// ¿Acepta el editor de sesión esta ganancia de etapa en una orden (`channel.set {inputGainDb}`,
/// WS-211 b)? Sí si es finita y está en [kStageGainMinDb, kStageGainMaxDb]; NaN, +inf y -inf, no.
/// @thread any @blocking rt
[[nodiscard]] constexpr bool isAcceptedStageGainDb(float gainDb) noexcept
{
    return gainDb >= kStageGainMinDb && gainDb <= kStageGainMaxDb;
}

/// Satura una ganancia de etapa leída de una sesión (un double del JSON) sin conversiones fuera de rango: por encima
/// del tope (+inf incluido) queda en kStageGainMaxDb, por debajo del mínimo (-inf incluido) en kStageGainMinDb y NaN en
/// 0 dB (neutro: aquí no hay «lo que ya sonaba» que conservar), todos marcados como saturados; el resto, tal cual. Un
/// valor que el editor aceptaría por protocolo nunca se marca como saturado. @thread any @blocking rt
[[nodiscard]] constexpr SavedGain saturateStageGainDb(double gainDb) noexcept
{
    constexpr auto kMin = static_cast<double>(kStageGainMinDb);
    constexpr auto kMax = static_cast<double>(kStageGainMaxDb);
    if (gainDb >= kMin && gainDb <= kMax)
        return {static_cast<float>(gainDb), false};
    if (gainDb > kMax)
        return {kStageGainMaxDb, true};
    if (gainDb < kMin)
        return {kStageGainMinDb, true};
    return {0.0f, true}; // NaN
}

/// Ganancia lineal de una ganancia de etapa: 10^(dB/20), con dB saturado a [kStageGainMinDb, kStageGainMaxDb] como red
/// de seguridad de lo que no pasó por el editor de sesión, y NaN como 0 dB. 0 dB da exactamente 1 (el audio no toca la
/// señal: bit a bit). Sin suelo de silencio. La calcula main al publicar la palabra de control; el audio sólo sigue la
/// rampa de host hacia ese valor. @thread any @blocking rt
[[nodiscard]] inline float stageLinearGain(float gainDb) noexcept
{
    if (std::isnan(gainDb) || gainDb == 0.0f)
        return 1.0f;
    const float db = std::clamp(gainDb, kStageGainMinDb, kStageGainMaxDb);
    return static_cast<float>(std::pow(10.0, static_cast<double>(db) / 20.0));
}
// --- fin WS-211 ---
} // namespace backlinedsp::graph_detail
