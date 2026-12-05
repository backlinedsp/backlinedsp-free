#pragma once

// Máquina de estados del motor de audio (WS-010) sobre EngineState (AudioDevice.h). Sólo main cambia el estado;
// cualquier hilo puede leerlo. No es API pública.
//
// Transiciones válidas (cualquier estado distinto de Closed puede pasar a Closed con close()):
//   Closed     -> Starting                         open()
//   Starting   -> Running | Error | DeviceLost     fin de open(); DeviceLost si era un reintento
//   Running    -> Starting | DeviceLost            reabrir; driver perdido
//   DeviceLost -> Starting                         reintento automático
//   Error      -> Starting                         nuevo open()

#include "backlinedsp/audio/AudioDevice.h"

#include <atomic>
#include <string_view>

namespace backlinedsp::audio_detail
{
/// Nombre estable en minúsculas ("closed", "starting", "running", "device-lost", "error").
/// @thread any @owner vista a un literal estático @blocking rt
std::string_view toString(EngineState state) noexcept;

/// @thread transitionTo: main; state: any @owner AudioEngine @blocking rt
class EngineStateMachine
{
public:
    /// ¿Se permite pasar de `from` a `to`? Las auto-transiciones no se permiten.
    /// @thread any @owner valor @blocking rt
    static bool isAllowed(EngineState from, EngineState to) noexcept;

    /// @thread any @owner valor @blocking rt
    [[nodiscard]] EngineState state() const noexcept;

    /// Cambia al estado `to` si la transición es válida; si no, no cambia nada y devuelve false.
    /// @thread main @owner sin transferencia @blocking rt
    bool transitionTo(EngineState to) noexcept;

private:
    std::atomic<EngineState> state_{EngineState::Closed};
};
} // namespace backlinedsp::audio_detail
