#pragma once

#include "backlinedsp/ui/DesignText.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

// Escala dB de medidores y faders (lógica pura). Rango lineal en dB de -60 a +6; -60 se muestra como "-inf".
namespace backlinedsp::ui
{
inline constexpr float kMinDb = -60.0f;
inline constexpr float kMaxDb = 6.0f;
inline constexpr float kAmberFromDb = -12.0f; // por debajo: verde
inline constexpr float kRedFromDb = 0.0f;     // 0 dBFS o más: rojo (clip)

// Niveles que recibe un medidor; sin dependencia del motor (el enlace llega en WS-031).
struct MeterLevels
{
    float peakDb = kMinDb;
    float rmsDb = kMinDb;
};

enum class MeterZone
{
    Green,
    Amber,
    Red
};

constexpr float clampDb(float db) noexcept
{
    if (!(db == db)) // NaN
        return kMinDb;
    return db < kMinDb ? kMinDb : (db > kMaxDb ? kMaxDb : db);
}

// WS-211 (c): rango de la ganancia de entrada (WS-215 retiró la de salida). Espeja `kStageGainMinDb/MaxDb` del motor
// (core/src/graph/GainRange.h): si cambia allí, tiene que cambiar aquí. El remoto web no enseña ni limita esta
// ganancia. WS-229 (b): el tope pasó de +24 a +12 dB (el 0 queda a dos tercios del recorrido).
inline constexpr float kStageMinDb = -24.0f;
inline constexpr float kStageMaxDb = 12.0f;

constexpr float clampStageDb(float db) noexcept
{
    if (!(db == db)) // NaN
        return 0.0f;
    return db < kStageMinDb ? kStageMinDb : (db > kStageMaxDb ? kStageMaxDb : db);
}

constexpr float dbToFraction(float db) noexcept
{
    return (clampDb(db) - kMinDb) / (kMaxDb - kMinDb);
}

constexpr float fractionToDb(float f) noexcept
{
    const float c = !(f == f) ? 0.0f : (f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f));
    return kMinDb + c * (kMaxDb - kMinDb);
}

// Píxeles de barra (desde abajo) para un nivel, en una altura dada.
inline int dbToPixels(float db, int heightPx) noexcept
{
    return static_cast<int>(std::lround(dbToFraction(db) * static_cast<float>(std::max(heightPx, 0))));
}

constexpr MeterZone zoneForDb(float db) noexcept
{
    return db >= kRedFromDb ? MeterZone::Red : (db >= kAmberFromDb ? MeterZone::Amber : MeterZone::Green);
}

inline std::string formatDb(float db)
{
    return formatDbUnitText(static_cast<double>(db)); // WS-140: formateador único (DesignText.h)
}
} // namespace backlinedsp::ui
