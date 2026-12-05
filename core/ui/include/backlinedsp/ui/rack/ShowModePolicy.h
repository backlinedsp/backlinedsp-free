#pragma once

// Política del modo SHOW (WS-036). Pura y sin JUCE: la consulta el MockEngine hoy y el motor real
// (WS-017) mañana, para rechazar por protocolo los mismos comandos que la UI atenúa. También contiene el gesto de
// confirmación para desactivar el modo SHOW (pulsación larga o doble toque, sin diálogos modales).

#include <cstdint>

namespace backlinedsp::ui
{
/// Comandos de la vista Rack y de la pantalla de snapshots que la política clasifica.
enum class RackCommand : std::uint8_t
{
    // Operativos con el modo SHOW activo
    SetBypass,
    SetChainBypass,
    SetMute,
    SetSolo,
    SetTrim,
    RecallSnapshot,
    SaveSnapshot,
    RenameSnapshot,
    SetSnapshotColour,
    SetSnapshotTrigger,
    SetShowMode,
    ResetXruns,   ///< WS-034
    SetSendLevel, ///< WS-044: ganancia y mute de un envío, control continuo
    // Bloqueados con el modo SHOW activo
    MovePlugin,
    CopyPlugin,
    RemovePlugin,
    AddPlugin, ///< también cargar/reemplazar un plugin
    AddChannel,
    RemoveChannel,
    MoveChannel,
    ChangeDevice,
    ChangeSampleRate, ///< WS-034
    ChangeBufferSize, ///< WS-034
    SetPatch,         ///< WS-034: asignar/quitar entradas y salidas físicas (routing)
    RunLoopback,      ///< WS-034: emite señal por las salidas, nunca durante el show
    UpdateSnapshot,   ///< WS-034 (decisión del proyecto en WS-036): sobrescribir un snapshot en directo es un riesgo
    DeleteSnapshot,
    SetSnapshotKeyTrigger, ///< WS-103: asignar la tecla de disparo de un snapshot; en directo se queda como está
    // WS-044: cambian el routing, así que el modo SHOW los bloquea
    Connect,
    Disconnect,
    AddSumNode,
    RemoveHostNode,
    AddSend,
    RemoveSend,
    AddBus,
    ToLinear,
    SetSendPre,    ///< WS-044 (b): cambiar un envío de pre a post-fader altera el grafo
    SetSendTarget, ///< WS-162: cambiar el destino de un envío (`send.set {to}`, WS-161) altera el grafo
    // WS-061: Ajustes queda en sólo lectura (salvo el indicador MIDI) con el modo SHOW activo
    SetMidiDevice,
    MidiLearn,
    RemoveBinding,
    ChangeAppearance,
    // WS-050 (b): el pánico es un control, no una edición: nunca lo bloquea el modo SHOW (aprender su MIDI sí:
    // MidiLearn)
    SetPanic,
    // WS-048 (b): el presupuesto de latencia es configuración de la sesión: en SHOW es sólo lectura
    SetLatencyBudget,
    // WS-114 (d): el modo Mapping se ve con SHOW, pero añadir o editar una asignación está bloqueado como aprender y
    // quitar
    AddBinding,    ///< `control.binding.add`
    UpdateBinding, ///< `control.binding.update`
    // WS-252 (c), E5: en SHOW no se cambia ni se quita la salida de escucha (un solo podría ir a donde no toca); el
    // nivel y el punto PFL/AFL, como los solos, siguen operativos
    SetListenOutputs, ///< `listen.set {out}`
    ClearListen,      ///< `listen.clear`
    SetListenLevel,   ///< `listen.set` con sólo `point` y/o `gainDb`
    // WS-249 (b): sesiones. Nueva, Abrir (y reciente) y Volver a la versión guardada cargan otra sesión: el modo SHOW
    // las bloquea (el motor ya responde `show.locked`). Guardar y Guardar como… valen con SHOW (no son comandos de la
    // lista).
    NewSession,   ///< `session.new`
    OpenSession,  ///< `session.load`
    RevertSession ///< `session.revert`
};

/// ¿Cambia el routing, la carga de plugins, el dispositivo (tipo, tasa, buffer) o sobrescribe/borra snapshots? Esos son
/// los comandos que el modo SHOW bloquea. Los parámetros, bypass, mute/solo, trim, el recall, guardar uno nuevo,
/// renombrar, color, disparador y reiniciar el contador de xruns siguen operativos. "Actualizar" snapshot se bloquea
/// desde WS-034 (decisión del proyecto en el cierre de WS-036: riesgo de sobrescritura en directo).
[[nodiscard]] constexpr bool isLockedByShowMode(RackCommand command) noexcept
{
    switch (command)
    {
    case RackCommand::MovePlugin:
    case RackCommand::CopyPlugin:
    case RackCommand::RemovePlugin:
    case RackCommand::AddPlugin:
    case RackCommand::AddChannel:
    case RackCommand::RemoveChannel:
    case RackCommand::MoveChannel:
    case RackCommand::ChangeDevice:
    case RackCommand::ChangeSampleRate:
    case RackCommand::ChangeBufferSize:
    case RackCommand::SetPatch:
    case RackCommand::RunLoopback:
    case RackCommand::UpdateSnapshot:
    case RackCommand::DeleteSnapshot:
    case RackCommand::SetSnapshotKeyTrigger:
    case RackCommand::Connect:
    case RackCommand::Disconnect:
    case RackCommand::AddSumNode:
    case RackCommand::RemoveHostNode:
    case RackCommand::AddSend:
    case RackCommand::RemoveSend:
    case RackCommand::AddBus:
    case RackCommand::ToLinear:
    case RackCommand::SetSendPre:
    case RackCommand::SetSendTarget:
    case RackCommand::SetMidiDevice:
    case RackCommand::MidiLearn:
    case RackCommand::RemoveBinding:
    case RackCommand::ChangeAppearance:
    case RackCommand::SetLatencyBudget:
    case RackCommand::AddBinding:
    case RackCommand::UpdateBinding:
    case RackCommand::SetListenOutputs:
    case RackCommand::ClearListen:
    case RackCommand::NewSession:
    case RackCommand::OpenSession:
    case RackCommand::RevertSession:
        return true;
    default:
        return false;
    }
}

/// Política consultable: `ShowModePolicy{showModeActive}.isAllowed(command)`.
class ShowModePolicy
{
public:
    constexpr explicit ShowModePolicy(bool showModeActive) noexcept : active_(showModeActive)
    {
    }

    [[nodiscard]] constexpr bool active() const noexcept
    {
        return active_;
    }
    [[nodiscard]] constexpr bool isAllowed(RackCommand command) const noexcept
    {
        return !active_ || !isLockedByShowMode(command);
    }

private:
    bool active_;
};

/// Gesto de confirmación sin diálogo: mantener pulsado `holdMs`, o (si `allowDoubleTap`) tocar dos veces en
/// `doubleTapMs`. Máquina de estados pura: la UI le pasa el tiempo en milisegundos.
class ConfirmGesture
{
public:
    static constexpr std::int64_t holdMs = 1000;
    static constexpr std::int64_t doubleTapMs = 1500;

    enum class Outcome : std::uint8_t
    {
        None,
        Armed,    ///< primer toque corto: la UI avisa "toca otra vez o mantén"
        Confirmed ///< pulsación larga cumplida o segundo toque a tiempo
    };

    explicit constexpr ConfirmGesture(bool allowDoubleTap = true) noexcept : allowDoubleTap_(allowDoubleTap)
    {
    }

    /// Empieza el contacto.
    void press(std::int64_t nowMs) noexcept
    {
        holding_ = true;
        pressAt_ = nowMs;
    }

    /// Llamar periódicamente mientras hay contacto. Confirma al cumplir la pulsación larga (una sola vez).
    Outcome tick(std::int64_t nowMs) noexcept
    {
        if (holding_ && nowMs - pressAt_ >= holdMs)
        {
            holding_ = false;
            armedUntil_ = 0;
            return Outcome::Confirmed;
        }
        return Outcome::None;
    }

    /// Fin del contacto. Un contacto corto arma el doble toque; el siguiente dentro de la ventana confirma.
    Outcome release(std::int64_t nowMs) noexcept
    {
        if (!holding_)
            return Outcome::None;                               // ya confirmado por pulsación larga
        const bool heldLongEnough = nowMs - pressAt_ >= holdMs; // soltado sin tick intermedio
        holding_ = false;
        if (heldLongEnough)
        {
            armedUntil_ = 0;
            return Outcome::Confirmed;
        }
        if (!allowDoubleTap_)
            return Outcome::None;
        if (armedUntil_ != 0 && nowMs <= armedUntil_)
        {
            armedUntil_ = 0;
            return Outcome::Confirmed;
        }
        armedUntil_ = nowMs + doubleTapMs;
        return Outcome::Armed;
    }

    void cancel() noexcept
    {
        holding_ = false;
        armedUntil_ = 0;
    }

    [[nodiscard]] bool holding() const noexcept
    {
        return holding_;
    }
    [[nodiscard]] bool armed(std::int64_t nowMs) const noexcept
    {
        return armedUntil_ != 0 && nowMs <= armedUntil_;
    }
    /// Progreso de la pulsación larga 0..1 (para la barra de relleno).
    [[nodiscard]] float holdProgress(std::int64_t nowMs) const noexcept
    {
        if (!holding_)
            return 0.0f;
        const auto elapsed = nowMs - pressAt_;
        return elapsed <= 0 ? 0.0f
                            : (elapsed >= holdMs ? 1.0f : static_cast<float>(elapsed) / static_cast<float>(holdMs));
    }

private:
    bool allowDoubleTap_;
    bool holding_ = false;
    std::int64_t pressAt_ = 0;
    std::int64_t armedUntil_ = 0;
};
} // namespace backlinedsp::ui
