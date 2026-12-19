// Servicio de control del motor (WS-018). Ver ControlService.h.

#include "control/ControlService.h"

#include "protocol/EngineTexts.h" // WS-334 (3a)

#include <algorithm> // WS-179 (c)

namespace backlinedsp
{
namespace
{
// --- WS-179 (c) ---
/// Disparadores del pedal: los bindings de pánico que el hilo *midi* puede resolver sin main. Un PC con banco no (el
/// banco lo sigue el router de main), ni un PC sin banco al que un binding de PC con banco del mismo programa le
/// puede ganar en main (ControlRouter::resolve prefiere el más específico). Como mucho kMaxUrgentPanicTriggers.
std::vector<UrgentPanicTrigger> urgentPanicTriggers(const ControlMap& map)
{
    const auto bankedPcMayWin = [&](const MidiSource& source)
    {
        return std::any_of(map.bindings.begin(), map.bindings.end(),
                           [&](const Binding& other)
                           {
                               const auto& o = other.source;
                               return o.kind == MidiSourceKind::ProgramChange && o.bank && o.number == source.number &&
                                      (o.channel == 0 || source.channel == 0 || o.channel == source.channel);
                           });
    };
    std::vector<UrgentPanicTrigger> triggers;
    triggers.reserve(kMaxUrgentPanicTriggers);
    for (const auto& binding : map.bindings)
    {
        if (binding.action.kind != ControlActionKind::Panic)
            continue;
        const auto& source = binding.source;
        if (source.channel < 0 || source.channel > 16 || source.number < 0 || source.number > 127)
            continue;
        UrgentPanicTrigger trigger;
        trigger.channel = static_cast<std::uint8_t>(source.channel);
        trigger.number = static_cast<std::uint8_t>(source.number);
        switch (source.kind)
        {
        case MidiSourceKind::Note:
            trigger.kind = MidiKind::Note;
            break;
        case MidiSourceKind::ControlChange:
            trigger.kind = MidiKind::ControlChange;
            break;
        case MidiSourceKind::ProgramChange:
            if (source.bank || bankedPcMayWin(source))
                continue;
            trigger.kind = MidiKind::ProgramChange;
            break;
        }
        if (triggers.size() < kMaxUrgentPanicTriggers &&
            std::find(triggers.begin(), triggers.end(), trigger) == triggers.end())
            triggers.push_back(trigger);
    }
    return triggers;
}

/// Activar el pánico (la acción `panic` con `state: true`, sin alternar): lo que significa un mensaje del pedal que ya
/// lo pidió al audio, también un PC.
ControlCommand urgentPanicOn()
{
    ControlCommand command;
    command.kind = ControlActionKind::Panic;
    command.state = true;
    command.toggle = false;
    return command;
}
// --- fin WS-179 (c) ---

ControlCommand fromOsc(const OscMessage& message)
{
    ControlCommand command;
    switch (message.kind)
    {
    case OscMessage::Kind::SnapshotRecall:
        command.kind = ControlActionKind::RecallSnapshot;
        command.snapshot = SnapshotId{static_cast<std::uint32_t>(message.integer)};
        break;
    case OscMessage::Kind::SnapshotStep:
        command.kind = ControlActionKind::StepSnapshot;
        command.step = message.integer;
        break;
    case OscMessage::Kind::ParamSet:
        command.kind = ControlActionKind::SetParam;
        command.param = {message.plugin, message.param};
        command.value = message.value;
        break;
    }
    return command;
}

/// WS-334 (3a): la causa con forma de un fallo al abrir MIDI (`engine.cause.control.midi*`); vacía sin fallo.
std::string midiCauseOf(MidiOpenFailure failure, const std::string& device)
{
    switch (failure)
    {
    case MidiOpenFailure::None:
        return {};
    case MidiOpenFailure::NotFound:
        return engine_texts::causeToText(engine_texts::causeControlMidiNotFound(device));
    case MidiOpenFailure::OpenFailed:
        return engine_texts::causeToText(engine_texts::causeControlMidiOpenFailed(device));
    }
    return {};
}

/// Ídem para el OSC (`engine.cause.control.osc*`), con los datos que ya guarda `OscOpenFailure`.
std::string oscCauseOf(const OscOpenFailure& failure)
{
    switch (failure.kind)
    {
    case OscOpenFailure::Kind::None:
        return {};
    case OscOpenFailure::Kind::InPortBusy:
        return engine_texts::causeToText(engine_texts::causeControlOscInPortBusy(failure.inPort));
    case OscOpenFailure::Kind::ReceiveFailed:
        return engine_texts::causeToText(engine_texts::causeControlOscReceiveFailed(failure.inPort));
    case OscOpenFailure::Kind::OutputFailed:
        return engine_texts::causeToText(
            engine_texts::causeControlOscOutputFailed(failure.outHost, failure.outPort, failure.inPort));
    }
    return {};
}
} // namespace

ControlService::ControlService(std::shared_ptr<MidiInbox> inbox)
    : inbox_(inbox ? std::move(inbox) : std::make_shared<MidiInbox>())
{
}

void ControlService::configure(const ControlMap& map)
{
    if (map.midiDevice != openedDevice_)
    {
        midi_.close();
        midiError_.clear();
        midiCause_.clear();
        openedDevice_ = map.midiDevice;
        if (!map.midiDevice.empty())
        {
            midiError_ = midi_.open(map.midiDevice, *inbox_); // si falla se sigue sin dispositivo
            midiCause_ = midiCauseOf(midi_.lastFailure(), map.midiDevice);
        }
    }

    // Sólo cuenta lo que afecta a los sockets: enabled, puertos y host.
    const std::optional<OscSettings> wanted = map.osc.enabled ? std::optional<OscSettings>(map.osc) : std::nullopt;
    // WS-340: `openedOsc_` refleja lo que de verdad está abierto; si la apertura falla queda vacío y reaplicar los
    // mismos ajustes reintenta. Con un error pendiente y el OSC apagado también se pasa por aquí para limpiar el error.
    if (wanted != openedOsc_ || (!wanted && !oscError_.empty()))
    {
        osc_.close();
        oscError_.clear();
        oscCause_.clear();
        oscFailure_ = {};
        openedOsc_.reset();
        if (wanted)
        {
            oscError_ = osc_.open(wanted->inPort, wanted->outHost, wanted->outPort);
            oscFailure_ = osc_.lastFailure();
            oscCause_ = oscCauseOf(oscFailure_);
            if (oscError_.empty())
                openedOsc_ = wanted;
        }
    }
    publishUrgentPanicTriggers(map); // WS-179 (c)
}

void ControlService::close()
{
    midi_.close();
    osc_.close();
    openedDevice_.clear();
    openedOsc_.reset();
    // WS-179 (c) ronda 3 (R2): cerrado el control, la bandeja deja de pedir el atajo: nadie drenaría ni confirmaría
    // esas peticiones. configure() los vuelve a publicar si se reabre.
    if (urgentPanicEnabled_)
    {
        inbox_->setUrgentPanicTriggers({}, false);
        publishedTriggers_.clear();
        publishedLearnArmed_ = false;
        triggersPublished_ = false;
    }
}

ControlPoll ControlService::poll(const ControlMap& map, std::span<const Snapshot> snapshots,
                                 Learn::Clock::time_point now)
{
    ControlPoll result;
    result.learnExpired = learn_.expire(now);

    std::vector<Binding> bindings;
    bool bindingsReady = false;
    inbox_->drainWithUrgency( // WS-179 (c): con las peticiones de pánico urgente de cada mensaje
        [&](const MidiMessage& message, const UrgentPanicMarks& marks)
        {
            if (message.kind != MidiKind::NoteOff) // WS-050: el monitor de WS-062 sigue mostrando PC, Note y CC
                result.lastMidi = message;
            // WS-179 (c): contado => aplicado. Lo que el pedal ya pidió al audio se aplica aquí como activar, en su
            // sitio y sea cual sea el mapa ahora (una sesión nueva sin ese binding, un learn armado después): si no, el
            // audio saldría solo del pánico sin que nadie lo apagara.
            if (marks.count() != 0)
            {
                result.events.push_back({ControlEvent::Source::Midi, urgentPanicOn()});
                result.urgentPanics += marks.count();
            }
            if (learn_.armed())
            {
                if (auto binding = learn_.onMessage(message))
                    result.learned.push_back(std::move(*binding));
                return; // con el learn armado nada más se ejecuta
            }
            if (!bindingsReady)
            {
                bindings = effectiveBindings(map, snapshots);
                bindingsReady = true;
            }
            for (const auto& command : router_.resolve(bindings, message))
                if (!(marks.own && command.kind == ControlActionKind::Panic)) // WS-179 (c): su pánico ya va arriba
                    result.events.push_back({ControlEvent::Source::Midi, command});
        });
    osc_.drain([&](const OscMessage& message)
               { result.events.push_back({ControlEvent::Source::Osc, fromOsc(message)}); });
    // WS-179 (c): pedal descartado con la bandeja llena y sin mensajes detrás: se aplica al final, también activar.
    if (const auto overflow = inbox_->takeUrgentOverflow(); overflow != 0)
    {
        result.events.push_back({ControlEvent::Source::Midi, urgentPanicOn()});
        result.urgentPanics += overflow;
    }
    publishUrgentPanicTriggers(map); // WS-179 (c): el learn pudo armarse, caducar o capturar
    return result;
}

// --- WS-179 (c) ---
void ControlService::setUrgentPanic(std::shared_ptr<UrgentPanic> urgent)
{
    urgentPanicEnabled_ = urgent != nullptr;
    inbox_->setUrgentPanic(std::move(urgent));
    triggersPublished_ = false;
}

void ControlService::publishUrgentPanicTriggers(const ControlMap& map)
{
    if (!urgentPanicEnabled_)
        return;
    auto triggers = urgentPanicTriggers(map);
    const bool learnArmed = learn_.armed();
    if (triggersPublished_ && triggers == publishedTriggers_ && learnArmed == publishedLearnArmed_)
        return;
    inbox_->setUrgentPanicTriggers(triggers, learnArmed);
    publishedTriggers_ = std::move(triggers);
    publishedLearnArmed_ = learnArmed;
    triggersPublished_ = true;
}
// --- fin WS-179 (c) ---

void ControlService::sendActiveSnapshot(SnapshotId id, std::string_view name)
{
    osc_.sendActiveSnapshot(id, name);
}

std::string ControlService::lastError() const
{
    if (!actionError_.empty())
        return actionError_;
    return midiError_.empty() ? oscError_ : midiError_;
}

std::string ControlService::lastErrorCause() const
{
    if (!actionError_.empty())
        return actionCause_;
    return midiError_.empty() ? oscCause_ : midiCause_;
}

void ControlService::setActionError(std::string error, std::string cause)
{
    actionError_ = std::move(error);
    actionCause_ = actionError_.empty() ? std::string() : std::move(cause);
}

std::uint64_t ControlService::dropped() const noexcept
{
    return inbox_->dropped() + osc_.dropped();
}

bool ControlService::midiOpen() const noexcept
{
    return midi_.isOpen();
}

bool ControlService::oscOpen() const noexcept
{
    return osc_.isOpen();
}

std::uint16_t ControlService::oscInPort() const noexcept
{
    return osc_.inPort();
}
} // namespace backlinedsp
