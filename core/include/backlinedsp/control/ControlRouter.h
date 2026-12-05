#pragma once

// Interpretación de los mensajes de control (WS-018): MIDI -> acciones concretas y MIDI learn. Puro y testeable: no
// abre dispositivos ni toca la sesión; el motor aplica lo que devuelve (ControlService, core/src/control).
// Todo corre en el hilo principal (los mensajes llegan por MidiInbox, ver MidiInput.h).

#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/MidiMessage.h"
#include "backlinedsp/snapshots/Snapshot.h"

#include <array>
#include <chrono>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Acción ya resuelta, lista para que el motor la aplique por el camino de los comandos del protocolo.
/// @thread any @owner valor @blocking no
struct ControlCommand
{
    ControlActionKind kind = ControlActionKind::RecallSnapshot;
    SnapshotId snapshot;       ///< RecallSnapshot
    int step = 0;              ///< StepSnapshot
    ParamAddress param;        ///< SetParam
    float value = 0.0f;        ///< SetParam: normalizado 0..1 ya con rango e inversión
    PluginId plugin;           ///< SetBypass
    ChannelId channel;         ///< SetMute
    bool state = false;        ///< SetBypass / SetMute / Panic: estado pedido (si !toggle)
    bool toggle = false;       ///< SetBypass / SetMute: alternar (Note y PC no llevan estado); Panic: sólo PC
    std::uint32_t binding = 0; ///< binding de origen (0 = implícito)
};

/// Bindings guardados + los implícitos de `Snapshot::trigger` (PC canal/programa -> recall de ese snapshot).
/// @thread main @owner devuelve una copia @blocking no (asigna)
std::vector<Binding> effectiveBindings(const ControlMap& map, std::span<const Snapshot> snapshots);

/// Resuelve mensajes MIDI contra bindings. Guarda el último bank select (CC0/CC32) de cada canal para los Program
/// Change con `bank`; si hay bindings con banco y sin banco para el mismo PC, gana el que lleva banco.
/// @thread main @owner el motor @blocking no (asigna el resultado)
class ControlRouter
{
public:
    [[nodiscard]] std::vector<ControlCommand> resolve(std::span<const Binding> bindings, const MidiMessage& message);

private:
    struct Bank
    {
        int msb = -1; ///< -1 = no recibido
        int lsb = -1;
    };
    std::array<Bank, 16> banks_{};
};

/// MIDI learn: captura el siguiente mensaje MIDI y lo convierte en un binding para la acción armada. Se cancela solo a
/// los kLearnTimeout. Los CC0/CC32 (bank select) no se capturan: se acumulan y se guardan como `bank` del PC siguiente.
/// @thread main @owner el motor @blocking no
class Learn
{
public:
    static constexpr std::chrono::seconds kLearnTimeout{30};
    using Clock = std::chrono::steady_clock;

    /// Arma el learn para `action` (sustituye al anterior). @thread main
    void arm(const ControlAction& action, std::string label, Clock::time_point now);
    void cancel();
    [[nodiscard]] bool armed() const noexcept
    {
        return action_.has_value();
    }
    [[nodiscard]] const std::optional<ControlAction>& action() const noexcept
    {
        return action_;
    }

    /// Desarma si pasó el tiempo; true si acaba de caducar. Llamar desde pump().
    bool expire(Clock::time_point now);

    /// Con learn armado, captura el mensaje y devuelve el binding (id 0: lo asigna quien lo guarda) y desarma.
    /// @thread main
    std::optional<Binding> onMessage(const MidiMessage& message);

private:
    struct Bank
    {
        int msb = -1;
        int lsb = -1;
    };
    std::optional<ControlAction> action_;
    std::string label_;
    Clock::time_point armedAt_{};
    std::array<Bank, 16> banks_{};
};
} // namespace backlinedsp
