#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/ThemeTokens.h"

#include <algorithm>
#include <iterator>

namespace backlinedsp::ui
{
std::string triggerText(const std::optional<MidiProgramChange>& trigger)
{
    if (!trigger)
        return i18n::tr("app.cues.trigger.none");
    return i18n::tr("app.cues.trigger.full", {{"channel", trigger->channel}, {"program", trigger->program}});
}

std::string triggerShortText(const std::optional<MidiProgramChange>& trigger)
{
    if (!trigger)
        return {};
    return i18n::tr("app.cues.trigger.short", {{"channel", trigger->channel}, {"program", trigger->program}});
}

int stepNumber(int value, int delta, int lo, int hi) noexcept
{
    return std::clamp(value + delta, lo, hi);
}

bool isValidProgramChange(const MidiProgramChange& pc) noexcept
{
    return pc.channel >= kMidiChannelMin && pc.channel <= kMidiChannelMax && pc.program >= kMidiProgramMin &&
           pc.program <= kMidiProgramMax;
}

int indexOfSnapshot(const RackState& state, SnapshotId id) noexcept
{
    for (std::size_t i = 0; i < state.snapshots.size(); ++i)
        if (state.snapshots[i].id == id)
            return static_cast<int>(i);
    return -1;
}

std::optional<int> duplicateTriggerIndex(const RackState& state, SnapshotId self, const MidiProgramChange& pc) noexcept
{
    for (std::size_t i = 0; i < state.snapshots.size(); ++i)
        if (state.snapshots[i].id != self && state.snapshots[i].trigger && *state.snapshots[i].trigger == pc)
            return static_cast<int>(i);
    return std::nullopt;
}

std::string cueLabel(int number, const std::string& name)
{
    // El nombre por defecto («Cue N») es un dato que se guarda en la sesión (ADR-0019 §10); aquí sólo se compara con
    // él.
    if (name == "Cue " + std::to_string(number))
        return i18n::tr("app.cues.label.plain", {{"number", number}});
    return i18n::tr("app.cues.label.named", {{"number", number}, {"name", std::string_view(name)}});
}

std::string nextSnapshotName(const RackState& state)
{
    for (std::size_t n = state.snapshots.size() + 1;; ++n)
    {
        const auto candidate = "Cue " + std::to_string(n);
        const bool taken = std::any_of(state.snapshots.begin(), state.snapshots.end(),
                                       [&](const SnapshotView& s) { return s.name == candidate; });
        if (!taken)
            return candidate;
    }
}

int snapshotColourIndex(std::uint32_t argb) noexcept
{
    const auto* begin = std::begin(kSnapshotColours);
    const auto* end = std::end(kSnapshotColours);
    const auto* it = std::find(begin, end, argb);
    return static_cast<int>(it - begin);
}

int selectionAfterRemoval(int removedIndex, int newCount) noexcept
{
    if (newCount <= 0)
        return -1;
    return std::min(removedIndex, newCount - 1);
}

std::string snapshotCountText(const RackState& state)
{
    return i18n::tr("app.cues.count", {{"count", state.snapshots.size()}});
}

// ---- WS-103: tecla de disparo del snapshot

bool isReservedForSnapshotKey(const KeyChord& chord) noexcept
{
    if (!chord.valid())
        return true;
    if (isReservedChord(chord))
        return true;
    switch (chord.key)
    {
    // Navegación y edición: son del foco y de los campos de texto, con o sin modificadores.
    case Key::Escape:
    case Key::Space: // incluye Ctrl+Espacio, el pánico
    case Key::Enter:
    case Key::Tab:
    case Key::Backspace:
    case Key::Delete:
    case Key::Left:
    case Key::Right:
    case Key::Up:
    case Key::Down:
    case Key::Home:
    case Key::End:
    // Snapshot anterior/siguiente de la app.
    case Key::PageUp:
    case Key::PageDown:
        return true;
    default:
        break;
    }
    if (!chord.hasModifier())
    {
        // [ y ] pasan de snapshot; 1..5 abren los modos (Rack, Cadena, Cues, Canales, Mapping; WS-114 b); la 6
        // (Directo, retirado en WS-227) sigue sin poder asignarse a un snapshot hasta que se decida liberarla.
        // `isReservedChord` no los incluye (invalidaría disparadores ya guardados): sólo se impide asignarlos ahora.
        if (chord.key == Key::LeftBracket || chord.key == Key::RightBracket)
            return true;
        if (chord.key >= digitKey(1) && chord.key <= digitKey(6))
            return true;
    }
    if (chord.primary && !chord.alt && !chord.shift && chord.key == Key::Comma)
    {
        return true; // Ctrl/Cmd+, abre Ajustes (WS-114 b)
    }
    // Deshacer / rehacer (Ctrl/Cmd+Z, con o sin Mayús).
    if (chord.primary && !chord.alt && chord.key == letterKey('Z'))
        return true;
    // Cerrar la ventana en Windows.
    if (chord.alt && !chord.primary && !chord.shift && chord.key == functionKey(4))
        return true;
    return false;
}

KeyAssessment assessSnapshotKey(const RackState& state, SnapshotId self, const KeyChord& chord)
{
    KeyAssessment out;
    if (!chord.valid())
    {
        out.verdict = KeyVerdict::Unreadable;
        out.reason = i18n::tr("app.cues.key.unreadable");
        return out;
    }
    out.text = formatKeyChord(chord);
    if (isReservedForSnapshotKey(chord))
    {
        out.verdict = KeyVerdict::Reserved;
        out.reason = i18n::tr("app.cues.key.reserved", {{"key", std::string_view(keyChordLabel(chord))}});
        return out;
    }
    for (std::size_t i = 0; i < state.snapshots.size(); ++i)
    {
        const auto& other = state.snapshots[i];
        if (other.keyTrigger.empty())
            continue;
        const auto parsed = parseKeyChord(other.keyTrigger);
        if (!parsed || !(*parsed == chord))
            continue;
        if (other.id == self)
        {
            out.verdict = KeyVerdict::Same;
            return out;
        }
        out.verdict = KeyVerdict::InUse;
        out.other = other.id;
        out.otherIndex = static_cast<int>(i);
        out.otherName = other.name;
        return out;
    }
    out.verdict = KeyVerdict::Ok;
    return out;
}

KeyCaptureStep stepKeyCapture(const RackState& state, SnapshotId self, const KeyChord& chord)
{
    KeyCaptureStep step;
    if (!chord.hasModifier() && chord.key == Key::Escape)
    {
        step.kind = KeyCaptureStep::Kind::Cancel;
        return step;
    }
    if (!chord.hasModifier() && chord.key == Key::Backspace)
    {
        step.kind = KeyCaptureStep::Kind::Clear;
        return step;
    }
    step.assessment = assessSnapshotKey(state, self, chord);
    switch (step.assessment.verdict)
    {
    case KeyVerdict::Unreadable:
    case KeyVerdict::Reserved:
        step.kind = KeyCaptureStep::Kind::Reject;
        step.reason = step.assessment.reason;
        break;
    case KeyVerdict::Same:
        step.kind = KeyCaptureStep::Kind::Same;
        break;
    case KeyVerdict::InUse:
        step.kind = KeyCaptureStep::Kind::Conflict;
        break;
    case KeyVerdict::Ok:
        step.kind = KeyCaptureStep::Kind::Assign;
        break;
    }
    return step;
}

std::string snapshotKeyText(const std::string& keyTrigger, bool mac)
{
    if (keyTrigger.empty())
        return i18n::tr("app.cues.key.none");
    if (const auto chord = parseKeyChord(keyTrigger))
        return keyChordLabel(*chord, mac);
    return keyTrigger;
}

std::string keyInUseText(const KeyAssessment& assessment)
{
    return i18n::tr("app.cues.key.inUse",
                    {{"number", assessment.otherIndex + 1}, {"name", std::string_view(assessment.otherName)}});
}
} // namespace backlinedsp::ui
