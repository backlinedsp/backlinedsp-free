#pragma once

// Lógica pura de la pantalla de snapshots (WS-035): textos, selector numérico del Program Change, nombres por defecto
// y detección de disparadores repetidos. Sin JUCE: se prueba con Catch2.

#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <optional>
#include <string>

namespace backlinedsp::ui
{
inline constexpr int kMidiChannelMin = 1;
inline constexpr int kMidiChannelMax = 16;
inline constexpr int kMidiProgramMin = 0;
inline constexpr int kMidiProgramMax = 127;

/// "Program Change: canal 1, programa 2" o "Sin Program Change".
std::string triggerText(const std::optional<MidiProgramChange>& trigger);
/// "PC 1:2" para la fila de la lista; vacío si no hay disparador.
std::string triggerShortText(const std::optional<MidiProgramChange>& trigger);

/// Suma `delta` a `value` sin salir de [lo, hi] (selector numérico: no da la vuelta).
[[nodiscard]] int stepNumber(int value, int delta, int lo, int hi) noexcept;
/// Valor válido de un Program Change, con los límites MIDI (canal 1-16, programa 0-127).
[[nodiscard]] bool isValidProgramChange(const MidiProgramChange& pc) noexcept;

/// Posición del snapshot en la lista (-1 si no existe).
[[nodiscard]] int indexOfSnapshot(const RackState& state, SnapshotId id) noexcept;
/// Índice (0-based) de OTRO snapshot con el mismo disparador, para avisar antes de asignarlo.
[[nodiscard]] std::optional<int> duplicateTriggerIndex(const RackState& state, SnapshotId self,
                                                       const MidiProgramChange& pc) noexcept;
/// "Cue N" con el primer N libre a partir de la cantidad actual + 1.
std::string nextSnapshotName(const RackState& state);

/// Rótulo «Cue N: nombre»; si el nombre es exactamente el por defecto de ese número («Cue N») se queda en «Cue N», sin
/// repetirlo (WS-145). `number` es el 1-based de la lista. Pura.
[[nodiscard]] std::string cueLabel(int number, const std::string& name);
/// Posición en kSnapshotColours (8 si el color no es de la paleta).
[[nodiscard]] int snapshotColourIndex(std::uint32_t argb) noexcept;
/// Qué fila queda seleccionada tras borrar la de `removedIndex`; -1 si la lista queda vacía.
[[nodiscard]] int selectionAfterRemoval(int removedIndex, int newCount) noexcept;
/// "3 de 5" etc. para el encabezado: "Cues (N)".
std::string snapshotCountText(const RackState& state);

// ---- WS-103: tecla de disparo del snapshot (`keyTrigger`) editada desde la pantalla de Snapshots

enum class KeyVerdict : std::uint8_t
{
    Ok,         ///< se puede asignar
    Unreadable, ///< la pulsación no es una tecla del mapa (o está vacía)
    Reserved,   ///< la usa la app (navegación, paleta, pánico, deshacer…) o edita texto
    InUse,      ///< ya es de otro snapshot: hay que confirmar la reasignación
    Same        ///< ya es la tecla de este snapshot
};

struct KeyAssessment
{
    KeyVerdict verdict = KeyVerdict::Unreadable;
    std::string text;   ///< forma canónica que se guarda ("ctrl+F5"); vacía si no es utilizable
    std::string reason; ///< motivo para el usuario cuando no es Ok ("Es una tecla reservada de la app: …")
    SnapshotId other;   ///< InUse: el snapshot que la usa hoy
    int otherIndex = -1;
    std::string otherName;
};

/// ¿La tecla está reservada para la app y por eso no se puede asignar a un snapshot? Cubre las de `KeyMap::defaults()`
/// (1–5, PageUp/PageDown, [ y ], Ctrl+K/S, Esc, Ctrl+Espacio), deshacer/rehacer (Ctrl+Z), Alt+F4 y las teclas de
/// navegación o edición (flechas, Intro, Tab, Espacio, Retroceso, Supr, Inicio, Fin). Pura.
[[nodiscard]] bool isReservedForSnapshotKey(const KeyChord& chord) noexcept;

/// Valida `chord` como tecla de `self`: reservadas, repetidas en otro snapshot (comparando el chord interpretado, no el
/// texto: "Ctrl+1" y "cmd+1" son la misma) y la propia tecla. Pura.
[[nodiscard]] KeyAssessment assessSnapshotKey(const RackState& state, SnapshotId self, const KeyChord& chord);

/// WS-114 (d): qué hace una pulsación en modo captura de tecla. Lo comparten Cues (SnapshotsView) y Mapping, así que la
/// regla vive en un solo sitio.
struct KeyCaptureStep
{
    enum class Kind : std::uint8_t
    {
        Cancel,   ///< Esc sin modificadores: sale de la captura
        Clear,    ///< Retroceso sin modificadores: quita la tecla
        Reject,   ///< ilegible o reservada: sigue capturando, con `reason`
        Same,     ///< ya es la tecla de este snapshot
        Conflict, ///< la usa otro snapshot: hay que confirmar la reasignación (`assessment.other`)
        Assign    ///< se asigna `assessment.text`
    };
    Kind kind = Kind::Reject;
    KeyAssessment assessment;
    std::string reason;
};

/// Interpreta la pulsación `chord` mientras se captura la tecla de `self`. Pura.
[[nodiscard]] KeyCaptureStep stepKeyCapture(const RackState& state, SnapshotId self, const KeyChord& chord);

/// "F5", "Ctrl+1"… o "Sin tecla" si el texto está vacío; un texto ilegible se muestra tal cual.
[[nodiscard]] std::string snapshotKeyText(const std::string& keyTrigger, bool mac = false);
/// "Ya la usa 3 · Canción 3: ¿reasignar?"
[[nodiscard]] std::string keyInUseText(const KeyAssessment& assessment);
} // namespace backlinedsp::ui
