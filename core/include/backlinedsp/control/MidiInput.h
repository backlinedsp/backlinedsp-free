#pragma once

// Entrada MIDI del control externo (WS-018, ADR-0005). El callback del dispositivo corre en el hilo *midi* y sólo
// interpreta los bytes y los encola en un MidiInbox: sin asignar, sin locks, sin log. El hilo principal drena la
// bandeja en Engine::pump(). Sin JUCE en esta cabecera (juce::MidiInput vive en MidiInput.cpp).

#include "backlinedsp/control/MidiMessage.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp
{
// --- WS-179 (c) ---
class UrgentPanic; // backlinedsp/audio/UrgentPanic.h

/// Origen de un binding de pánico que la bandeja comprueba en push(), en el hilo del productor (el pedal): `Note`
/// (pulsar la nota), `ControlChange` (valor >= 64) o `ProgramChange` (alterna: sólo con el pánico apagado). `channel` 0
/// = omni.
/// @thread any @owner valor @blocking rt
struct UrgentPanicTrigger
{
    MidiKind kind = MidiKind::Note;
    std::uint8_t channel = 0; ///< 1-16; 0 = cualquiera
    std::uint8_t number = 0;  ///< nota, controlador o programa

    friend constexpr bool operator==(const UrgentPanicTrigger&, const UrgentPanicTrigger&) noexcept = default;
};

/// Disparadores de pánico que la bandeja comprueba como mucho; el resto de bindings de pánico van sólo por main.
inline constexpr std::size_t kMaxUrgentPanicTriggers = 16;

/// Peticiones de pánico urgente que trae un mensaje al drenarlo. Quien drena DEBE aplicar en esa posición el pánico
/// activo (antes de lo que haga el propio mensaje), sea cual sea el mapa en ese momento, y confirmar `count()` después
/// (invariante «contado ⇒ aplicado» de UrgentPanic). @thread main @owner valor @blocking rt
struct UrgentPanicMarks
{
    std::uint32_t earlier = 0; ///< de mensajes del pedal que no cupieron en la bandeja antes que éste
    bool own = false;          ///< este mensaje pidió el pánico en push(): su significado ya es «activar»

    /// Peticiones que hay que confirmar tras aplicar. @thread any @owner valor @blocking rt
    [[nodiscard]] std::uint32_t count() const noexcept
    {
        return earlier + (own ? 1u : 0u);
    }
};
// --- fin WS-179 (c) ---

/// Cola SPSC de mensajes MIDI: un productor (hilo *midi*, o un test) y un consumidor (main). Si está llena descarta el
/// mensaje y cuenta el descarte. @thread push: productor único; drain/dropped: main @owner dueño de la memoria
/// (reservada en el constructor) @blocking push: rt
class MidiInbox
{
public:
    /// @thread main @blocking no (asigna)
    explicit MidiInbox(std::size_t minCapacity = 1024);
    ~MidiInbox();
    MidiInbox(const MidiInbox&) = delete;
    MidiInbox& operator=(const MidiInbox&) = delete;

    /// Encola; false (y descarte contado) si está llena. @thread productor @blocking rt (sin asignar ni bloquear)
    bool push(const MidiMessage& message) noexcept;

    /// Entrega todo lo pendiente (como mucho `maxMessages`) y devuelve cuántos. WS-179 (c): las peticiones de pánico
    /// urgente que traigan los mensajes no se pierden: pasan a takeUrgentOverflow(). @thread main @blocking no
    std::size_t drain(const std::function<void(const MidiMessage&)>& handler, std::size_t maxMessages = 1024);

    /// Mensajes descartados por cola llena desde el principio. @thread any @blocking rt
    [[nodiscard]] std::uint64_t dropped() const noexcept;

    [[nodiscard]] std::size_t capacity() const noexcept;

    // --- WS-179 (c) ---
    /// Pánico urgente (el pedal): con un UrgentPanic y disparadores, push() pide el pánico (UrgentPanic::request())
    /// antes de encolar un mensaje que lo activa, sin esperar a main, y lo encola marcado. Con la cola llena el mensaje
    /// se descarta (y cuenta en dropped()) pero su petición no: viaja con el siguiente mensaje que entre o la recoge
    /// main con takeUrgentOverflow(). nullptr = sin atajo. La bandeja conserva cada objeto que recibe mientras viva (un
    /// productor puede estar usándolo); al cambiarlo, lo pendiente del anterior se confirma en él. @thread main
    /// @owner comparte la propiedad de `urgent` @blocking no (asigna)
    void setUrgentPanic(std::shared_ptr<UrgentPanic> urgent);

    /// Disparadores vigentes (los de los bindings de pánico; como mucho kMaxUrgentPanicTriggers) y si el learn está
    /// armado (entonces no hay atajo: el mensaje es para el learn). El productor los lee como un todo (secuencia tipo
    /// seqlock): si coincide con una escritura, ese mensaje va sólo por main. @thread main @owner copia los valores
    /// @blocking rt
    void setUrgentPanicTriggers(std::span<const UrgentPanicTrigger> triggers, bool learnArmed) noexcept;

    /// Como drain(), con las peticiones de pánico urgente de cada mensaje (ver UrgentPanicMarks). Las pedidas a un
    /// UrgentPanic anterior se confirman en él (ya no hay grafo que las lea). @thread main @owner sin transferencia
    /// @blocking no
    std::size_t drainWithUrgency(const std::function<void(const MidiMessage&, const UrgentPanicMarks&)>& handler,
                                 std::size_t maxMessages = 1024);

    /// Peticiones de pánico urgente pendientes que ningún mensaje drenado ha llevado (pedal descartado con la cola
    /// llena y sin mensajes detrás, o drenado con drain()). Main aplica el pánico activo al final de su vuelta y las
    /// confirma. @thread main @owner valor @blocking rt
    std::uint64_t takeUrgentOverflow() noexcept;

    /// El UrgentPanic vigente (el último que recibió setUrgentPanic(); nullptr = sin atajo). Diagnóstico y tests (ronda
    /// 3): lo mantiene vivo la bandeja. @thread any @owner la bandeja @blocking rt
    [[nodiscard]] const UrgentPanic* urgentPanic() const noexcept;
    // --- fin WS-179 (c) ---

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Dispositivo MIDI de entrada del sistema. @thread any @owner valor @blocking no
struct MidiDeviceInfo
{
    std::string id; ///< identificador estable del SO
    std::string name;
};

/// Lista los dispositivos MIDI de entrada. @thread main @owner copia @blocking sí (consulta al SO)
std::vector<MidiDeviceInfo> listMidiInputs();

/// Un dispositivo MIDI de entrada abierto que empuja en un MidiInbox. Nunca lo abre en exclusiva (MIDI en Windows y
/// macOS es compartido). @thread open/close/destructor: main; callback: hilo *midi* @owner el motor
/// @blocking open/close: sí
/// WS-334 (3a): por qué falló el último `MidiInputPort::open()`, sin texto: el motor lo compone en
/// `engine.cause.control.midiNotFound` y `midiOpenFailed`; el texto que devuelve `open()` queda para el registro.
enum class MidiOpenFailure : std::uint8_t
{
    None,      ///< abrió bien (o no se ha intentado)
    NotFound,  ///< no hay ningún dispositivo con ese id o nombre
    OpenFailed ///< existe, pero no se pudo abrir
};

class MidiInputPort
{
public:
    MidiInputPort();
    ~MidiInputPort();
    MidiInputPort(const MidiInputPort&) = delete;
    MidiInputPort& operator=(const MidiInputPort&) = delete;

    /// Abre `deviceIdOrName` (se busca por id y luego por nombre) y empieza a encolar en `inbox`, que debe vivir más
    /// que el puerto. Devuelve un error legible, o vacío si va bien. @thread main
    std::string open(const std::string& deviceIdOrName, MidiInbox& inbox);
    void close();
    [[nodiscard]] bool isOpen() const noexcept;
    /// El fallo del último `open()`; `None` si abrió bien. @thread main
    [[nodiscard]] MidiOpenFailure lastFailure() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace backlinedsp
