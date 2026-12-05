#pragma once

// WS-277 (a): lógica pura (sin JUCE) de los gestos del fader grande: la zona de agarre del mando, el paso de la rueda y
// la salvaguarda que impide que el fader se quede una rueda que estaba desplazando el Rack. Sólo el mando agarra: un
// clic o toque en el carril no cambia nada (riesgo en directo). La rueda mueve 1 dB por muesca (0,1 dB con Mayús).

#include <cstdint>

namespace backlinedsp::ui::fader
{
/// Tiempos de la salvaguarda de la rueda (D-4 de WS-277).
constexpr std::int64_t kWheelHoverMs = 250;      ///< el puntero lleva al menos esto dentro del fader
constexpr std::int64_t kWheelQuietMs = 400;      ///< el evento anterior de rueda llegó hace al menos esto (o fue suyo)
constexpr std::int64_t kWheelGestureEndMs = 300; ///< sin rueda durante esto, el gesto de rueda se cierra
/// Paso de la rueda con muescas, en dB (y con Mayús).
constexpr float kWheelNotchDb = 1.0f;
constexpr float kWheelFineDb = 0.1f;
/// Rueda suave (panel táctil): dB por unidad de `deltaY`.
constexpr float kWheelSmoothDbPerUnit = 12.0f;

/// Zona de agarre del mando a lo largo del recorrido: el mando ampliado hasta un mínimo de `ctl`, centrado en él.
struct Grip
{
    bool inZone = false;
    float offset = 0.0f; ///< `pos − centro del mando`: el arrastre resta este desplazamiento y no hay salto
};

/// Largo de la zona de agarre: el del mando, como mínimo `ctl`.
[[nodiscard]] float gripExtent(float thumbExtent, float ctl) noexcept;
[[nodiscard]] Grip gripAt(float pos, float thumbCentre, float thumbExtent, float ctl) noexcept;

/// Un evento de rueda tal como lo da JUCE.
struct WheelInput
{
    float deltaY = 0.0f;
    bool isSmooth = false;
    bool isInertial = false;
    bool isReversed = false;
    bool shift = false;
};

/// Cuántos dB mueve el evento. Muescas: `notchDb` (o `fineDb` con Mayús) en el sentido de la muesca. Suave: acumula
/// `deltaY × 12 dB` en `accumulatorDb` y aplica sólo múltiplos completos de `smoothQuantumDb` (por defecto, décimas; la
/// barra de la escucha, que cuantiza a 0,5 dB, lo pone a 0,5 para que un gesto lento no se pierda al cuantizar).
/// Inercia: 0 (y no toca el acumulador). Rueda arriba = subir (con `isReversed` al revés, como `juce::Slider`).
[[nodiscard]] float wheelStepDb(const WheelInput& in, float& accumulatorDb, float notchDb = kWheelNotchDb,
                                float fineDb = kWheelFineDb, float smoothQuantumDb = 0.1f) noexcept;

/// ¿Se queda el fader este evento de rueda? Sólo si el puntero lleva `hoverMs` dentro y el evento anterior de rueda
/// (de cualquier componente) llegó hace `quietMs` o fue suyo. Sin evento anterior, vale.
struct WheelGate
{
    std::int64_t nowMs = 0;
    std::int64_t hoverSinceMs = 0; ///< hora en que el puntero entró en el fader
    bool hasPrevious = false;
    std::int64_t previousMs = 0;
    bool previousWasOwn = false;
};
[[nodiscard]] bool wheelGoesToControl(const WheelGate& g, std::int64_t hoverMs = kWheelHoverMs,
                                      std::int64_t quietMs = kWheelQuietMs) noexcept;

/// ¿Ha pasado el tiempo sin rueda para cerrar el gesto?
[[nodiscard]] bool wheelGestureEnded(std::int64_t nowMs, std::int64_t lastWheelMs,
                                     std::int64_t endMs = kWheelGestureEndMs) noexcept;

/// WS-277 (rondas 5 y 6): un agarre (arrastre abierto o segunda pulsación pendiente) pertenece al puntero que lo abrió,
/// que se identifica por TIPO (ratón, dedo, lápiz) e ÍNDICE de la fuente: el ratón y el primer dedo comparten el índice
/// 0 en JUCE. ¿Un evento de ese puntero puede tocarlo? Sin agarre activo, cualquiera; con él, sólo su dueño.
[[nodiscard]] constexpr bool pointerOwnsGesture(bool gestureActive, int ownerType, int ownerIndex, int eventType,
                                                int eventIndex) noexcept
{
    return !gestureActive || (ownerType == eventType && ownerIndex == eventIndex);
}
} // namespace backlinedsp::ui::fader
