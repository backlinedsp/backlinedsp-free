#pragma once

// Servicio de control del motor (WS-018): agrupa el dispositivo MIDI, el extremo OSC, el router y el learn, y se los
// presenta al motor como "abre según el mapa" y "dame lo que llegó". Todo corre en main (ADR-0005); los hilos *midi* y
// de red de OSC sólo encolan (MidiInbox, OscEndpoint). No es API pública: vive en core/src.

#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/ControlRouter.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/control/Osc.h"

#include <memory>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Una acción resuelta y quién la pidió (`cause.source` del delta). @thread main
struct ControlEvent
{
    enum class Source : std::uint8_t
    {
        Midi,
        Osc
    };
    Source source = Source::Midi;
    ControlCommand command;
};

/// Resultado de un poll(). @thread main
struct ControlPoll
{
    std::vector<ControlEvent> events;
    std::vector<Binding> learned; ///< bindings capturados por el learn (id 0: los numera quien los guarda)
    bool learnExpired = false;
    std::optional<MidiMessage> lastMidi; ///< último mensaje MIDI drenado (WS-062), lo haya consumido o no el learn
    /// WS-179 (c): peticiones de pánico urgente (el pedal) que traían los mensajes drenados. Por cada mensaje que traía
    /// alguna, `events` lleva en su sitio un `panic` con `state: true` (sea cual sea el mapa ahora). Quien aplica
    /// `events` las confirma (UrgentPanic::acknowledge) después de aplicarlos: contado => aplicado.
    std::uint64_t urgentPanics = 0;
};

/// Servicio de control: main lo usa todo; los hilos *midi* y de red sólo encolan en las bandejas. @thread main @owner
/// el motor @blocking configure/close: sí (abren dispositivos y sockets); el resto no
class ControlService
{
public:
    /// `inbox` permite inyectar mensajes MIDI sin hardware (tests); nullptr = crea la suya.
    explicit ControlService(std::shared_ptr<MidiInbox> inbox = nullptr);

    /// Abre o cierra el dispositivo MIDI y el OSC según el mapa. Idempotente: sólo reabre lo que cambió. Un fallo se
    /// anota en lastError() y no impide seguir. @thread main @blocking sí (abre dispositivos y sockets)
    void configure(const ControlMap& map);
    void close();

    /// Drena MIDI y OSC y los resuelve contra el mapa y los triggers de los snapshots. @thread main
    ControlPoll poll(const ControlMap& map, std::span<const Snapshot> snapshots, Learn::Clock::time_point now);

    Learn& learn() noexcept
    {
        return learn_;
    }
    [[nodiscard]] const Learn& learn() const noexcept
    {
        return learn_;
    }

    /// Avisa por OSC de salida del snapshot activo. @thread main
    void sendActiveSnapshot(SnapshotId id, std::string_view name);

    /// Error de apertura o de aplicación más reciente; vacío si no hay. @thread main
    [[nodiscard]] std::string lastError() const;
    /// WS-334 (3a): la causa con forma de `lastError()` (JSON de `{"code", "args"}`); vacía = sin forma. @thread main
    [[nodiscard]] std::string lastErrorCause() const;
    /// `cause` = la causa con forma del error (vacía: texto sin forma, p. ej. el de otra orden).
    void setActionError(std::string error, std::string cause = {});

    /// Error de apertura del OSC (puerto ocupado...); vacío si abrió bien o está desactivado. @thread main
    [[nodiscard]] const std::string& oscError() const noexcept
    {
        return oscError_;
    }
    /// El mismo fallo con forma (WS-334, 2a3): puertos y host sin texto. `Kind::None` si abrió bien. @thread main
    [[nodiscard]] const OscOpenFailure& oscFailure() const noexcept
    {
        return oscFailure_;
    }

    [[nodiscard]] std::uint64_t dropped() const noexcept;
    [[nodiscard]] bool midiOpen() const noexcept;
    [[nodiscard]] bool oscOpen() const noexcept;
    [[nodiscard]] std::uint16_t oscInPort() const noexcept;

    // --- WS-179 (c) ---
    /// Pánico urgente del pedal: la bandeja pide el pánico en el hilo *midi* con los bindings de pánico del mapa, que
    /// configure() y poll() le publican (también si el learn está armado). Llamar antes de configure(), que abre el
    /// dispositivo. @thread main @blocking no
    void setUrgentPanic(std::shared_ptr<UrgentPanic> urgent);
    // --- fin WS-179 (c) ---

private:
    void publishUrgentPanicTriggers(const ControlMap& map); // WS-179 (c)

    std::shared_ptr<MidiInbox> inbox_;
    MidiInputPort midi_;
    OscEndpoint osc_;
    ControlRouter router_;
    Learn learn_;

    std::string openedDevice_;
    std::optional<OscSettings> openedOsc_;
    std::string midiError_;
    std::string oscError_;
    OscOpenFailure oscFailure_;
    std::string actionError_;
    std::string midiCause_;   ///< WS-334 (3a): causa con forma de `midiError_`
    std::string oscCause_;    ///< WS-334 (3a): causa con forma de `oscError_`
    std::string actionCause_; ///< WS-334 (3a): causa con forma de `actionError_`
    // --- WS-179 (c) ---
    bool urgentPanicEnabled_ = false;
    std::vector<UrgentPanicTrigger> publishedTriggers_;
    bool publishedLearnArmed_ = false;
    bool triggersPublished_ = false;
    // --- fin WS-179 (c) ---
};
} // namespace backlinedsp
