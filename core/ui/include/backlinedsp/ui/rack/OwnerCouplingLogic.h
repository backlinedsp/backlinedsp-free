#pragma once

// WS-123 (parte UI), lógica pura (sin JUCE ni Win32): la mitigación «soltar y recuperar» de la ventana del editor con
// dueño (ADR-0009, enmienda a la decisión 6; punto 4 bis de la tarea).
//
// Con `ownerWindow` el editor es una ventana *owned* de la app y el SO acopla sus colas de mensajes: si el hilo main
// del motor se bloquea (cargar un plugin, una sesión), activar o minimizar la app la congela hasta que el motor
// responda. La app evita el acoplamiento soltando la propiedad (`GWLP_HWNDPARENT = 0`) justo antes de las órdenes que
// pueden bloquear main y mientras el latido (WS-112) diga que main está ocupado o no conteste, y la recupera cuando el
// motor vuelve a estar libre. Esta clase sólo DECIDE (qué acción toca ante cada evento); el Win32 vive en OwnedWindows
// y la orquestación en EditorOwnership. @thread UI

#include <cstdint>
#include <string_view>

namespace backlinedsp::ui
{
/// Margen sobre el intervalo de `ping` (333 ms, WS-112) tras el cual la falta de `pong` cuenta como motor sin latido.
/// Con 300 ms de margen el límite es ≈ 633 ms; un `pong` por intervalo nunca lo supera.
inline constexpr std::int64_t kPongSilenceSlackMs = 300;
/// Una orden de las que sueltan sin respuesta tras tanto tiempo deja de contar (la respuesta se perdió y el latido es
/// normal); es el mismo tope que el motor da a una operación larga declarada (`kMainBusyPongMaxMs`).
inline constexpr std::int64_t kReleasePendingMaxMs = 10000;

class OwnerCoupling
{
public:
    /// Lo que quien llama tiene que hacer tras un evento.
    enum class Action : std::uint8_t
    {
        None,
        /// Soltar YA, desde el hilo de la UI, todas las ventanas owned de otros procesos: es la preventiva (antes de
        /// enviar una orden), con el motor todavía libre (0,3-0,7 ms medidos).
        Release,
        /// Soltarlas desde un hilo auxiliar: es la reactiva (`pong.busy` o sin latido), con el motor ya ocupado. El
        /// motor midió 121,6 ms soltando desde el hilo de mensajes de la app con main ocupado creando un editor, y <= 1
        /// ms desde un hilo auxiliar (ADR-0009, anexo D).
        ReleaseBackground,
        Recover,  ///< volver a ser su dueña (el motor está libre)
        ReopenAll ///< el motor volvió tras una caída: cerrar y reabrir con dueño las ventanas que queden sin él
    };

    /// ¿Esta orden puede bloquear main del motor más de 100 ms? `plugin.load` (el `plugin.add` de la tarea),
    /// `plugin.add`, `plugin.copy`, `plugin.replace`, `session.new`, `session.load` y `chain.importRfx` (aplicar una
    /// plantilla). Pura.
    [[nodiscard]] static bool releasesFor(std::string_view commandType) noexcept;

    /// Se va a enviar una orden (ANTES de enviarla). Release si hay que soltar antes. Sin motor, None.
    Action commandSent(std::string_view commandType, std::int64_t nowMs) noexcept;
    /// Llegó la respuesta (o el error) de una orden. Recover si ya no queda motivo para tener las ventanas sueltas.
    Action commandFinished(std::string_view commandType) noexcept;
    /// Llegó un `pong` (`busy` = lo contestó el hilo de red con main en una operación larga).
    Action pong(bool busy, std::int64_t nowMs) noexcept;
    /// Paso periódico: detecta la ausencia de `pong` y caduca las órdenes sin respuesta.
    Action tick(std::int64_t nowMs) noexcept;
    /// El enlace con el motor cayó (false) o se (re)estableció (true). Al caer no hay nada que soltar ni recuperar: el
    /// SO ya liberó las ventanas; al volver tras una caída, ReopenAll.
    Action engineConnected(bool connected, std::int64_t nowMs) noexcept;

    [[nodiscard]] bool released() const noexcept
    {
        return released_;
    }
    [[nodiscard]] bool engineUp() const noexcept
    {
        return engineUp_;
    }
    [[nodiscard]] int pendingCommands() const noexcept
    {
        return pending_;
    }
    [[nodiscard]] bool busy() const noexcept
    {
        return busy_;
    }
    [[nodiscard]] bool silent() const noexcept
    {
        return silent_;
    }
    /// Límite de silencio del latido en ms (por defecto 333 + 300).
    void setSilenceLimitMs(std::int64_t ms) noexcept
    {
        silenceLimitMs_ = ms;
    }
    [[nodiscard]] std::int64_t silenceLimitMs() const noexcept
    {
        return silenceLimitMs_;
    }

private:
    [[nodiscard]] Action evaluate(bool preventive) noexcept;

    bool engineUp_ = false;
    bool everUp_ = false;
    bool released_ = false;
    bool busy_ = false;
    bool silent_ = false;
    int pending_ = 0;
    std::int64_t lastSentMs_ = 0;
    std::int64_t lastPongMs_ = 0;
    std::int64_t silenceLimitMs_ = 333 + kPongSilenceSlackMs;
};
} // namespace backlinedsp::ui
