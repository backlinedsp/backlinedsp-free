#pragma once

// Lógica pura (sin JUCE) del botón de pánico (WS-050 b): cuánto lleva activo, el texto del botón, la puerta de doble
// pulsación del atajo de teclado y la fila "Pánico" de Ajustes › MIDI. El pánico es un control del motor (`panic.set`):
// no cambia la sesión ni lo bloquea el modo SHOW; sólo aprender su MIDI queda bloqueado en SHOW.

#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Reloj local monótono en ms (std::chrono::steady_clock). Es el reloj de `PanicInfo::clockLocalMs`.
[[nodiscard]] std::int64_t steadyNowMs() noexcept;

/// Milisegundos que lleva activo el pánico: `pong.clockMs - since` más el tiempo local desde ese pong. -1 si no está
/// activo o si no se puede saber (motor sin `since` o sin reloj en el pong). Nunca negativo. Pura.
[[nodiscard]] std::int64_t panicElapsedMs(const PanicInfo& panic, std::int64_t nowLocalMs) noexcept;

/// "12 s", "1 min 05 s", "1 h 02 min". Pura.
[[nodiscard]] std::string formatPanicDuration(std::int64_t elapsedMs);

/// Texto de estado: "activo · 12 s", "activo" (sin tiempo conocido) o vacío con el pánico apagado. Pura.
[[nodiscard]] std::string panicStatusText(const PanicInfo& panic, std::int64_t nowLocalMs);

/// Texto del botón: "PÁNICO" apagado; "PÁNICO activo · 12 s" encendido. Pura.
[[nodiscard]] std::string panicButtonText(const PanicInfo& panic, std::int64_t nowLocalMs);

/// Lo que se ve y lee un lector de pantalla: "Botón de pánico, desactivado" / "Botón de pánico, activo desde hace 12
/// s".
[[nodiscard]] std::string panicAccessibleName(const PanicInfo& panic, std::int64_t nowLocalMs);

/// Aviso que acompaña a un toque corto sobre el botón con el pánico activo.
inline constexpr const char* kPanicHoldHint = "Mant\xc3\xa9n pulsado PÁNICO 1 s para desactivarlo";

/// Puerta del atajo de teclado. Encender es una pulsación; apagar exige repetirla dentro de `kWindowMs` (evita
/// desactivarlo por error con un dedo de más). Máquina de estados pura: el tiempo lo pone quien llama.
class PanicKeyGate
{
public:
    static constexpr std::int64_t kWindowMs = 1500;

    enum class Outcome : std::uint8_t
    {
        TurnOn, ///< pánico apagado: mandar `panic.set {on:true}`
        Arm,    ///< pánico activo, primera pulsación: avisar «pulsa otra vez para desactivar»
        TurnOff ///< pánico activo, segunda pulsación a tiempo: mandar `panic.set {on:false}`
    };

    Outcome press(bool panicOn, std::int64_t nowMs) noexcept
    {
        if (!panicOn)
        {
            armedUntil_ = 0;
            return Outcome::TurnOn;
        }
        if (armedUntil_ != 0 && nowMs <= armedUntil_)
        {
            armedUntil_ = 0;
            return Outcome::TurnOff;
        }
        armedUntil_ = nowMs + kWindowMs;
        return Outcome::Arm;
    }
    void reset() noexcept
    {
        armedUntil_ = 0;
    }
    [[nodiscard]] bool armed(std::int64_t nowMs) const noexcept
    {
        return armedUntil_ != 0 && nowMs <= armedUntil_;
    }

private:
    std::int64_t armedUntil_ = 0;
};

// ---- Ajustes › MIDI ------------------------------------------------------------------------------------------------

/// La fila "Pánico" de Ajustes › MIDI: el mensaje MIDI que lo dispara.
struct PanicBindingRow
{
    std::string text; ///< "Nota 36 · canal 10" o "Sin asignar"
    bool assigned = false;
    bool learning = false; ///< la fila espera el próximo mensaje MIDI
    friend bool operator==(const PanicBindingRow&, const PanicBindingRow&) = default;
};

/// Ids de los bindings de pánico del control externo (para quitarlos o sustituirlos). Pura.
[[nodiscard]] std::vector<std::uint32_t> panicBindingIds(const ControlInfo& control);

/// Fila de Ajustes con el primer binding de pánico (describeMidiSource) o "Sin asignar". Pura.
[[nodiscard]] PanicBindingRow describePanicBinding(const ControlInfo& control, bool learning);

/// Por qué "Aprender" está deshabilitado en SHOW; vacío si no lo está. Pura.
[[nodiscard]] std::string panicLearnLockText(bool showMode);
} // namespace backlinedsp::ui
