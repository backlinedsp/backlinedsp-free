#pragma once

// Mapa de control externo de una sesión (WS-018): qué mensaje MIDI dispara qué acción y la
// configuración OSC. Datos puros, sin JUCE; viven en SessionModel::control y se guardan en la clave `control` de la
// sesión (ADR-0004). El `trigger.midi` de un Snapshot sigue siendo suyo y actúa como binding implícito
// ProgramChange -> RecallSnapshot (ver effectiveBindings() en ControlRouter.h).

#include "backlinedsp/Ids.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
/// Tipo de mensaje MIDI de un binding. @thread any @owner valor @blocking rt
enum class MidiSourceKind : std::uint8_t
{
    ProgramChange,
    Note,
    ControlChange
};

/// Origen MIDI de un binding. `channel` 1-16 o 0 = omni; `number` 0-127; `bank` = CC0*128 + CC32 (0-16383) que la
/// consola envía antes del Program Change (sólo aplica a ProgramChange). @thread any @owner valor @blocking no
struct MidiSource
{
    MidiSourceKind kind = MidiSourceKind::ProgramChange;
    int channel = 0;
    int number = 0;
    std::optional<int> bank;

    friend bool operator==(const MidiSource&, const MidiSource&) noexcept = default;
};

/// Texto estable de un origen: `pc:1:5`, `cc:*:7`, `note:10:36`, `pc:1:5:b129` (`*` = omni). Es lo que se guarda en la
/// sesión. @thread any @owner devuelve una copia @blocking no (asigna)
std::string toString(const MidiSource& source);

/// Inverso de toString(); nullopt si el texto no es válido (tipo, canal 1-16 o `*`, número 0-127, banco 0-16383).
/// @thread any @owner valor @blocking no
std::optional<MidiSource> parseMidiSource(std::string_view text);

/// Etiqueta legible para la UI ("PC 5 canal 1", "CC 7 omni"). @thread any @owner copia @blocking no (asigna)
std::string describe(const MidiSource& source);

/// Qué hace un binding. @thread any @owner valor @blocking rt
enum class ControlActionKind : std::uint8_t
{
    RecallSnapshot, ///< usa `snapshot`
    StepSnapshot,   ///< usa `step` (+1 siguiente, -1 anterior)
    SetParam,       ///< usa `param`, `min`, `max`, `inverted`
    SetBypass,      ///< usa `plugin`
    SetMute,        ///< usa `channel`
    /// WS-050: botón de pánico (`panic.set`), sin campos. Note = momentáneo (on al pulsar, off al soltar), CC >= 64 on
    /// y < 64 off, PC = alternar.
    Panic
};

/// Acción de un binding; sólo importan los campos que corresponden a `kind`. @thread any @owner valor @blocking no
struct ControlAction
{
    ControlActionKind kind = ControlActionKind::RecallSnapshot;
    SnapshotId snapshot;
    int step = 1;
    ParamAddress param;
    float min = 0.0f; ///< valor normalizado con el control al mínimo
    float max = 1.0f; ///< valor normalizado con el control al máximo
    bool inverted = false;
    PluginId plugin;
    ChannelId channel;

    friend bool operator==(const ControlAction&, const ControlAction&) noexcept = default;
};

/// Una asignación origen -> acción. `id` es persistente (`bd1`, `bd2`...) y no se reutiliza; 0 = implícito (derivado de
/// un trigger de snapshot, no se guarda). @thread any @owner valor @blocking no
struct Binding
{
    std::uint32_t id = 0;
    MidiSource source;
    ControlAction action;
    std::string label;
    std::string unknown;       ///< WS-195: claves desconocidas del binding (texto JSON); no se publican
    std::string actionUnknown; ///< WS-195: claves desconocidas de `action`; se vacían si una orden cambia la acción

    friend bool operator==(const Binding&, const Binding&) noexcept = default;
};

/// Texto del id de un binding ("bd3"). @thread any @owner devuelve una copia @blocking no (asigna)
std::string bindingIdToString(std::uint32_t id);

/// Inverso de bindingIdToString(); nullopt si no es "bd" + número > 0. @thread any @owner valor @blocking no
std::optional<std::uint32_t> parseBindingId(std::string_view text) noexcept;

/// OSC: entrada UDP y salida opcional. Fuera del rango 9470-9479 (protocolo) a propósito. @thread any @owner valor
/// @blocking no
struct OscSettings
{
    bool enabled = false;
    std::uint16_t inPort = 9000;
    std::string outHost; ///< vacío = sin salida
    std::uint16_t outPort = 9001;

    friend bool operator==(const OscSettings&, const OscSettings&) noexcept = default;
};

/// Mapa de control de la sesión. @thread main @owner SessionModel @blocking no
struct ControlMap
{
    std::string midiDevice; ///< id o nombre del dispositivo MIDI de entrada; vacío = ninguno
    std::vector<Binding> bindings;
    OscSettings osc;
    std::uint32_t nextBindingId = 1; ///< siguiente id libre; los ids no se reutilizan
    // --- WS-195: sólo en main; nunca en el audio ni en el estado publicado ---
    std::string unknown;    ///< WS-195: claves desconocidas de `control` (texto JSON)
    std::string oscUnknown; ///< WS-195: claves desconocidas de `control.osc`
    std::vector<std::string>
        foreignBindings; ///< WS-195: asignaciones enteras desconocidas (JSON); no disparan ni se publican
    // --- fin WS-195 ---

    friend bool operator==(const ControlMap&, const ControlMap&) noexcept = default;
};

/// ¿Es el mapa el de una sesión nueva (nada configurado)? Si lo es, la sesión no escribe la clave `control`.
/// @thread any @owner valor @blocking no
bool isDefault(const ControlMap& map);
} // namespace backlinedsp
