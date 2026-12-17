// Entrada MIDI (WS-018): MidiInbox sobre SpscQueue y puente con juce::MidiInput. Ver MidiInput.h.
// Regla del hilo *midi* (ADR-0005): handleIncomingMidiMessage() sólo interpreta bytes y hace tryPush. Sin asignar, sin
// locks, sin log.

#include "backlinedsp/control/MidiInput.h"

#include "audio/SpscQueue.h"
#include "backlinedsp/audio/UrgentPanic.h" // WS-179 (c)

#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <utility>

namespace backlinedsp
{
namespace
{
/// WS-179 (c): umbral del CC de un binding de pánico; el mismo que ControlRouter (kOnThreshold): >= 64 activa.
constexpr std::uint8_t kUrgentCcThreshold = 64;

/// Disparador empaquetado en 32 bits para leerlo con un solo atómico: bits 16-23 tipo, 8-15 canal, 0-7 número.
constexpr std::uint32_t packTrigger(const UrgentPanicTrigger& trigger) noexcept
{
    return (static_cast<std::uint32_t>(trigger.kind) << 16) | (static_cast<std::uint32_t>(trigger.channel) << 8) |
           static_cast<std::uint32_t>(trigger.number);
}
} // namespace

struct MidiInbox::Impl
{
    /// WS-179 (c): el mensaje y sus peticiones de pánico urgente: la suya (`own`) y las de mensajes del pedal que no
    /// cupieron antes (`earlier`), todas hechas a `urgent`.
    struct Item
    {
        MidiMessage message;
        std::uint32_t earlier = 0;
        bool own = false;
        UrgentPanic* urgent = nullptr;
    };

    explicit Impl(std::size_t capacity) : queue(capacity)
    {
    }
    audio_detail::SpscQueue<Item> queue;
    std::atomic<std::uint64_t> dropped{0};

    // --- WS-179 (c): pánico urgente (el pedal) ---
    std::atomic<UrgentPanic*> urgent{nullptr};
    std::vector<std::shared_ptr<UrgentPanic>> keepAlive; ///< main: todo objeto recibido vive lo que la bandeja
    /// Peticiones de mensajes del pedal que no cupieron: el productor las suma y las pasa al siguiente mensaje que
    /// entra; main recoge las que nadie llevó (takeUrgentOverflow). Cada unidad la toma uno solo (exchange).
    std::atomic<std::uint32_t> overflow{0};
    // Disparadores y learn, publicados por main con una secuencia tipo seqlock (impar = escribiendo).
    std::atomic<std::uint32_t> triggerSeq{0};
    std::array<std::atomic<std::uint32_t>, kMaxUrgentPanicTriggers> triggers{};
    std::atomic<std::uint32_t> triggerCount{0};
    std::atomic<bool> learnArmed{false};

    /// ¿Activa `message` el pánico según los disparadores vigentes? Lee la configuración entera y la descarta si main
    /// la estaba cambiando (entonces el mensaje va sólo por main: lo seguro). Sólo lecturas atómicas y copias en la
    /// pila: vale en el hilo *midi*. @thread productor @blocking rt
    [[nodiscard]] bool activates(const MidiMessage& message, const UrgentPanic& target) const noexcept
    {
        // Soltar una nota (NoteOff) o un CC por debajo del umbral apaga: eso va siempre por main.
        if (message.kind == MidiKind::NoteOff ||
            (message.kind == MidiKind::ControlChange && message.value < kUrgentCcThreshold))
            return false;
        const auto before = triggerSeq.load(std::memory_order_acquire);
        if ((before & 1u) != 0)
            return false;
        const bool armed = learnArmed.load(std::memory_order_relaxed);
        const auto count =
            std::min(triggerCount.load(std::memory_order_relaxed), static_cast<std::uint32_t>(kMaxUrgentPanicTriggers));
        std::array<std::uint32_t, kMaxUrgentPanicTriggers> snapshot{};
        for (std::uint32_t i = 0; i < count; ++i)
            snapshot[i] = triggers[i].load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (triggerSeq.load(std::memory_order_relaxed) != before || armed)
            return false; // a medio escribir, o el mensaje es para el learn
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const auto packed = snapshot[i];
            const auto kind = static_cast<MidiKind>((packed >> 16) & 0xFFu);
            const auto channel = static_cast<std::uint8_t>((packed >> 8) & 0xFFu);
            const auto number = static_cast<std::uint8_t>(packed & 0xFFu);
            if (kind != message.kind || number != message.number || (channel != 0 && channel != message.channel))
                continue;
            // PC alterna: con el pánico puesto (o pedido y sin aplicar), pulsar es apagar y lo decide main.
            return kind != MidiKind::ProgramChange || (!target.applied() && !target.forced());
        }
        return false;
    }
    // --- fin WS-179 (c) ---
};

MidiInbox::MidiInbox(std::size_t minCapacity) : impl_(std::make_unique<Impl>(minCapacity))
{
}

MidiInbox::~MidiInbox() = default;

bool MidiInbox::push(const MidiMessage& message) noexcept
{
    // WS-179 (c): el pedal pide el pánico antes de encolar: el audio lo aplica en el bloque siguiente sin main.
    UrgentPanic* const target = impl_->urgent.load(std::memory_order_acquire);
    Impl::Item item{message, 0, false, nullptr};
    if (target != nullptr)
    {
        item.own = impl_->activates(message, *target);
        if (item.own)
            target->request();
        item.earlier = impl_->overflow.exchange(0, std::memory_order_acq_rel); // las que no cupieron, en orden
        if (item.own || item.earlier != 0)
            item.urgent = target;
    }
    if (impl_->queue.tryPush(item))
        return true;
    // Llena: el mensaje se pierde, sus peticiones de pánico no (M1): esperan al siguiente mensaje o a main.
    if (const auto carried = item.earlier + (item.own ? 1u : 0u); carried != 0)
        impl_->overflow.fetch_add(carried, std::memory_order_acq_rel);
    impl_->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
}

std::size_t MidiInbox::drain(const std::function<void(const MidiMessage&)>& handler, std::size_t maxMessages)
{
    // WS-179 (c): quien no mira las marcas no las pierde: pasan a takeUrgentOverflow().
    return drainWithUrgency(
        [&](const MidiMessage& message, const UrgentPanicMarks& marks)
        {
            if (marks.count() != 0)
                impl_->overflow.fetch_add(marks.count(), std::memory_order_acq_rel);
            handler(message);
        },
        maxMessages);
}

// --- WS-179 (c) ---
std::size_t MidiInbox::drainWithUrgency(const std::function<void(const MidiMessage&, const UrgentPanicMarks&)>& handler,
                                        std::size_t maxMessages)
{
    std::size_t count = 0;
    Impl::Item item;
    UrgentPanic* const current = impl_->urgent.load(std::memory_order_acquire);
    while (count < maxMessages && impl_->queue.tryPop(item))
    {
        UrgentPanicMarks marks;
        if (item.urgent != nullptr && item.urgent != current)
            item.urgent->acknowledge(item.earlier + (item.own ? 1u : 0u)); // de otro motor: ya no hay grafo que lo lea
        else if (item.urgent != nullptr)
        {
            marks.earlier = item.earlier;
            marks.own = item.own;
        }
        handler(item.message, marks);
        ++count;
    }
    return count;
}

void MidiInbox::setUrgentPanic(std::shared_ptr<UrgentPanic> urgent)
{
    auto& keep = impl_->keepAlive;
    if (urgent && std::find(keep.begin(), keep.end(), urgent) == keep.end())
        keep.push_back(urgent);
    UrgentPanic* const previous = impl_->urgent.exchange(urgent.get(), std::memory_order_acq_rel);
    // Lo que el objeto anterior dejó sin llevar no lo aplicará nadie (era de otro motor).
    if (const auto left = impl_->overflow.exchange(0, std::memory_order_acq_rel); left != 0 && previous != nullptr)
        previous->acknowledge(left);
}

const UrgentPanic* MidiInbox::urgentPanic() const noexcept
{
    return impl_->urgent.load(std::memory_order_acquire);
}

void MidiInbox::setUrgentPanicTriggers(std::span<const UrgentPanicTrigger> triggers, bool learnArmed) noexcept
{
    // Un solo escritor (main): secuencia impar mientras se escribe; el productor descarta lo que lea a medias (M2).
    const auto sequence = impl_->triggerSeq.load(std::memory_order_relaxed);
    impl_->triggerSeq.store(sequence + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    const auto count = std::min(triggers.size(), kMaxUrgentPanicTriggers);
    for (std::size_t i = 0; i < count; ++i)
        impl_->triggers[i].store(packTrigger(triggers[i]), std::memory_order_relaxed);
    impl_->triggerCount.store(static_cast<std::uint32_t>(count), std::memory_order_relaxed);
    impl_->learnArmed.store(learnArmed, std::memory_order_relaxed);
    impl_->triggerSeq.store(sequence + 2, std::memory_order_release);
}

std::uint64_t MidiInbox::takeUrgentOverflow() noexcept
{
    return impl_->overflow.exchange(0, std::memory_order_acq_rel);
}
// --- fin WS-179 (c) ---

std::uint64_t MidiInbox::dropped() const noexcept
{
    return impl_->dropped.load(std::memory_order_relaxed);
}

std::size_t MidiInbox::capacity() const noexcept
{
    return impl_->queue.capacity();
}

std::vector<MidiDeviceInfo> listMidiInputs()
{
    std::vector<MidiDeviceInfo> devices;
    for (const auto& device : juce::MidiInput::getAvailableDevices())
        devices.push_back({device.identifier.toStdString(), device.name.toStdString()});
    return devices;
}

struct MidiInputPort::Impl : public juce::MidiInputCallback
{
    /// @thread *midi* (callback de JUCE). Sólo encola.
    void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& message) override
    {
        if (inbox == nullptr)
            return;
        if (const auto parsed =
                parseMidiBytes(message.getRawData(), static_cast<std::size_t>(message.getRawDataSize())))
            inbox->push(*parsed);
    }

    std::unique_ptr<juce::MidiInput> input;
    MidiInbox* inbox = nullptr;
    MidiOpenFailure failure = MidiOpenFailure::None; ///< WS-334 (3a): el fallo del último open()
};

MidiInputPort::MidiInputPort() : impl_(std::make_unique<Impl>())
{
}

MidiInputPort::~MidiInputPort()
{
    close();
}

std::string MidiInputPort::open(const std::string& deviceIdOrName, MidiInbox& inbox)
{
    close();
    impl_->failure = MidiOpenFailure::None;
    juce::String identifier;
    const auto devices = juce::MidiInput::getAvailableDevices();
    for (const auto& device : devices)
        if (device.identifier.toStdString() == deviceIdOrName)
            identifier = device.identifier;
    if (identifier.isEmpty())
        for (const auto& device : devices)
            if (device.name.toStdString() == deviceIdOrName)
                identifier = device.identifier;
    if (identifier.isEmpty())
    {
        impl_->failure = MidiOpenFailure::NotFound;
        return "No se encontró el dispositivo MIDI \"" + deviceIdOrName + "\"";
    }

    impl_->inbox = &inbox;
    impl_->input = juce::MidiInput::openDevice(identifier, impl_.get());
    if (!impl_->input)
    {
        impl_->inbox = nullptr;
        impl_->failure = MidiOpenFailure::OpenFailed;
        return "No se pudo abrir el dispositivo MIDI \"" + deviceIdOrName + "\"";
    }
    impl_->input->start();
    return {};
}

void MidiInputPort::close()
{
    if (impl_->input)
    {
        impl_->input->stop();
        impl_->input.reset(); // el destructor de juce::MidiInput espera a que termine el callback en curso
    }
    impl_->inbox = nullptr;
}

MidiOpenFailure MidiInputPort::lastFailure() const noexcept
{
    return impl_->failure;
}

bool MidiInputPort::isOpen() const noexcept
{
    return impl_->input != nullptr;
}
} // namespace backlinedsp
