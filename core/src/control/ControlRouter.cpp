// Router de control y MIDI learn (WS-018). Ver ControlRouter.h.

#include "backlinedsp/control/ControlRouter.h"

#include <algorithm>

namespace backlinedsp
{
namespace
{
constexpr std::uint8_t kBankSelectMsb = 0;
constexpr std::uint8_t kBankSelectLsb = 32;
constexpr int kOnThreshold = 64; ///< un CC de 64 en adelante cuenta como "pulsado" / "activo"

MidiSourceKind sourceKindOf(MidiKind kind)
{
    switch (kind)
    {
    case MidiKind::ProgramChange:
        return MidiSourceKind::ProgramChange;
    case MidiKind::Note:
    case MidiKind::NoteOff: // WS-050: el soltar de la misma nota
        return MidiSourceKind::Note;
    case MidiKind::ControlChange:
        return MidiSourceKind::ControlChange;
    }
    return MidiSourceKind::ControlChange;
}

template <typename BankArray> void trackBank(BankArray& banks, const MidiMessage& message)
{
    if (message.kind != MidiKind::ControlChange || message.channel < 1 || message.channel > 16)
        return;
    auto& bank = banks[static_cast<std::size_t>(message.channel - 1)];
    if (message.number == kBankSelectMsb)
        bank.msb = message.value;
    else if (message.number == kBankSelectLsb)
        bank.lsb = message.value;
}

/// Banco actual del canal (CC0*128 + CC32) o -1 si la consola no ha enviado ninguno.
template <typename Bank> int currentBank(const Bank& bank)
{
    if (bank.msb < 0 && bank.lsb < 0)
        return -1;
    return std::max(bank.msb, 0) * 128 + std::max(bank.lsb, 0);
}

bool matches(const MidiSource& source, const MidiMessage& message, int bank)
{
    if (source.kind != sourceKindOf(message.kind) || source.number != message.number)
        return false;
    if (source.channel != 0 && source.channel != message.channel)
        return false;
    if (source.bank && message.kind == MidiKind::ProgramChange && *source.bank != bank)
        return false;
    return true;
}

std::optional<ControlCommand> makeCommand(const Binding& binding, const MidiMessage& message)
{
    const auto& action = binding.action;
    const bool isCc = message.kind == MidiKind::ControlChange;
    ControlCommand command;
    command.kind = action.kind;
    command.binding = binding.id;
    // WS-050: soltar una nota sólo significa algo para el pánico momentáneo; el resto de acciones lo ignoran.
    if (message.kind == MidiKind::NoteOff && action.kind != ControlActionKind::Panic)
        return std::nullopt;
    switch (action.kind)
    {
    case ControlActionKind::RecallSnapshot:
        if (isCc && message.value < kOnThreshold)
            return std::nullopt; // soltar el botón no dispara
        command.snapshot = action.snapshot;
        return command;
    case ControlActionKind::StepSnapshot:
        if (isCc && message.value < kOnThreshold)
            return std::nullopt;
        command.step = action.step < 0 ? -1 : 1;
        return command;
    case ControlActionKind::SetParam:
    {
        // PC no lleva valor: se interpreta como "pulsación completa".
        float normalized = message.kind == MidiKind::ProgramChange ? 1.0f : static_cast<float>(message.value) / 127.0f;
        if (action.inverted)
            normalized = 1.0f - normalized;
        command.param = action.param;
        command.value = std::clamp(action.min + (action.max - action.min) * normalized, 0.0f, 1.0f);
        return command;
    }
    case ControlActionKind::SetBypass:
    case ControlActionKind::SetMute:
        command.plugin = action.plugin;
        command.channel = action.channel;
        if (isCc)
            command.state = message.value >= kOnThreshold;
        else
            command.toggle = true;
        return command;
    case ControlActionKind::Panic: // WS-050: Note momentáneo, CC por umbral, PC alterna
        if (message.kind == MidiKind::ProgramChange)
            command.toggle = true;
        else if (isCc)
            command.state = message.value >= kOnThreshold;
        else
            command.state = message.kind == MidiKind::Note;
        return command;
    }
    return std::nullopt;
}
} // namespace

std::vector<Binding> effectiveBindings(const ControlMap& map, std::span<const Snapshot> snapshots)
{
    std::vector<Binding> all = map.bindings;
    for (const auto& snapshot : snapshots)
    {
        if (!snapshot.trigger)
            continue;
        Binding implicit;
        implicit.source = {MidiSourceKind::ProgramChange, snapshot.trigger->channel, snapshot.trigger->program, {}};
        implicit.action.kind = ControlActionKind::RecallSnapshot;
        implicit.action.snapshot = snapshot.id;
        all.push_back(std::move(implicit));
    }
    return all;
}

std::vector<ControlCommand> ControlRouter::resolve(std::span<const Binding> bindings, const MidiMessage& message)
{
    trackBank(banks_, message);
    const int bank = (message.channel >= 1 && message.channel <= 16)
                         ? currentBank(banks_[static_cast<std::size_t>(message.channel - 1)])
                         : -1;

    std::vector<ControlCommand> withBank;
    std::vector<ControlCommand> withoutBank;
    for (const auto& binding : bindings)
    {
        if (!matches(binding.source, message, bank))
            continue;
        if (const auto command = makeCommand(binding, message))
            (binding.source.bank ? withBank : withoutBank).push_back(*command);
    }
    // El binding con banco es más específico: si algo lo cumple, el PC genérico no dispara.
    return withBank.empty() ? withoutBank : withBank;
}

void Learn::arm(const ControlAction& action, std::string label, Clock::time_point now)
{
    action_ = action;
    label_ = std::move(label);
    armedAt_ = now;
    banks_ = {};
}

void Learn::cancel()
{
    action_.reset();
    label_.clear();
}

bool Learn::expire(Clock::time_point now)
{
    if (!armed() || now - armedAt_ < kLearnTimeout)
        return false;
    cancel();
    return true;
}

std::optional<Binding> Learn::onMessage(const MidiMessage& message)
{
    if (!armed())
        return std::nullopt;
    if (message.kind == MidiKind::NoteOff)
        return std::nullopt; // WS-050: soltar una tecla no se aprende (el learn sigue armado)
    if (message.kind == MidiKind::ControlChange &&
        (message.number == kBankSelectMsb || message.number == kBankSelectLsb))
    {
        trackBank(banks_, message); // bank select: se guarda para el PC siguiente, no se captura
        return std::nullopt;
    }
    Binding binding;
    binding.source.kind = sourceKindOf(message.kind);
    binding.source.channel = message.channel;
    binding.source.number = message.number;
    if (message.kind == MidiKind::ProgramChange)
        if (const int bank = currentBank(banks_[static_cast<std::size_t>(message.channel - 1)]); bank >= 0)
            binding.source.bank = bank;
    binding.action = *action_;
    binding.label = label_.empty() ? describe(binding.source) : label_;
    cancel();
    return binding;
}
} // namespace backlinedsp
