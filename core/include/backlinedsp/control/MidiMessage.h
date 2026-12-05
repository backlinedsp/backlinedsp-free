#pragma once

// Mensaje MIDI ya interpretado (WS-018): lo que el control externo entiende de un dispositivo. Sin JUCE y trivialmente
// copiable, para cruzar del hilo *midi* al hilo principal por una cola SPSC (ADR-0005 §4).

#include <cstddef>
#include <cstdint>
#include <optional>

namespace backlinedsp
{
/// Tipos de mensaje que el control externo usa. @thread any @owner valor @blocking rt
enum class MidiKind : std::uint8_t
{
    ProgramChange,
    Note, ///< sólo Note On con velocidad > 0
    ControlChange,
    /// WS-050: Note Off (o Note On con velocidad 0). Sólo lo usa el binding momentáneo del pánico; el resto de
    /// acciones, el learn y `state.control.lastMessage` lo ignoran.
    NoteOff
};

/// Mensaje MIDI de canal. `number` es el programa (PC), la nota (Note, NoteOff) o el controlador (CC); `value` es la
/// velocidad (Note, NoteOff) o el valor del CC; en PC vale 0. @thread any @owner valor @blocking rt
struct MidiMessage
{
    MidiKind kind = MidiKind::ControlChange;
    std::uint8_t channel = 1; ///< 1-16
    std::uint8_t number = 0;  ///< 0-127
    std::uint8_t value = 0;   ///< 0-127

    friend constexpr bool operator==(const MidiMessage&, const MidiMessage&) noexcept = default;
};

/// Interpreta los bytes crudos de un mensaje de canal. Note Off y Note On con velocidad 0 dan NoteOff (WS-050).
/// nullopt si no interesa (sistema, aftertouch, pitch bend...) o si está truncado. No asigna ni bloquea.
/// @thread any (incluido el hilo *midi*) @owner valor @blocking rt
std::optional<MidiMessage> parseMidiBytes(const std::uint8_t* data, std::size_t size) noexcept;
} // namespace backlinedsp
