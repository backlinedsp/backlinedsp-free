#pragma once

// Comandos audio.* del motor que no abren el dispositivo (WS-022): audio.listDevices (nombres por backend y, con
// `detail`, cada dispositivo descrito) y audio.describeDevice. Las descripciones corren en el hilo de dispositivos de
// AudioEngine (probeAsync) y el `result` llega cuando terminan, nunca bloqueando main ni el latido. Abrir el
// dispositivo desde el motor (audio.setDevice) es de WS-056. No es API pública.
//
// WS-241: crear el AudioEngine puede esperar al sistema (macOS: servidor de CoreMIDI y HAL, hasta 4,75 s medidos). Si
// el dueño da un trabajo de calentamiento (WarmUpProvider), la primera orden de audio lo lanza en un hilo propio y las
// órdenes de audio esperan en una cola sin bloquear main; pump() las atiende en orden cuando termina (el motor se crea
// entonces en main, ya sin esperas). Sin calentamiento todo sigue como antes: se responde dentro de handle().

#include "backlinedsp/audio/AudioEngine.h"
#include "backlinedsp/protocol/Commands.h"
#include "backlinedsp/protocol/ProtocolServer.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp
{
/// JSON de una descripción (resultado de audio.describeDevice y `engine.audio.device` del estado).
/// @thread any @owner devuelve una copia @blocking no
nlohmann::json audioDeviceDescriptionJson(const AudioDeviceDescription& description);

/// JSON de un backend en audio.listDevices: nombres por lado, defectos del sistema y `devices` ligeros ({name,
/// isInput, isOutput}) para quien sólo lee `devices` (StateProjection de la UI). @thread any @owner copia @blocking no
nlohmann::json audioBackendJson(const AudioBackendDevices& names);

/// Atiende audio.listDevices y audio.describeDevice. @thread main @owner el motor (EngineImpl) @blocking ver métodos
class AudioCommands
{
public:
    using EngineFactory = std::function<std::unique_ptr<AudioEngine>()>;
    /// WS-241: trabajo lento previo a crear el AudioEngine, sin afinidad de hilo (corre en un hilo propio).
    using WarmUp = std::function<void()>;
    /// WS-241: se consulta en main con la primera orden de audio mientras no exista el AudioEngine; devuelve el trabajo
    /// de calentamiento o vacío si no hace falta.
    using WarmUpProvider = std::function<WarmUp()>;

    /// `factory` vacía = createAudioEngine(). `revision` da la revisión del estado al responder. `warmUp` vacío = sin
    /// calentamiento (WS-241). @thread main @owner toma las funciones @blocking no (el AudioEngine se crea con el
    /// primer comando)
    AudioCommands(EngineFactory factory, std::function<std::uint64_t()> revision, WarmUpProvider warmUp = {});

    /// Destruye el AudioEngine: las sondas pendientes no responden; las órdenes que esperaban al calentamiento sí
    /// (como en reset()). @thread main @owner sin transferencia @blocking sí (espera a la descripción en curso)
    ~AudioCommands();

    AudioCommands(const AudioCommands&) = delete;
    AudioCommands& operator=(const AudioCommands&) = delete;

    /// Si `envelope` es audio.listDevices o audio.describeDevice, se queda `reply`, responde (ahora, al terminar el
    /// calentamiento de WS-241 o al terminar la sonda) y devuelve true. @thread main @owner toma `reply` si devuelve
    /// true @blocking sí (listar nombres: ms; nunca el calentamiento, que va en su hilo)
    bool handle(const CommandEnvelope& envelope, ReplyFn& reply);

    /// Atiende en orden las órdenes que esperaban al calentamiento si ya terminó (WS-241) y entrega las sondas
    /// terminadas (responde a sus comandos). Llamar desde Engine::pump().
    /// @thread main @owner sin transferencia @blocking no (listar nombres tras el calentamiento: ms)
    void pump();

    /// WS-241: ¿hay órdenes esperando al calentamiento? @thread main @owner sin transferencia @blocking no
    bool warmingUp() const noexcept;

    /// WS-241: ejecuta en main una orden retenida (la vuelve a pasar el motor). @thread main
    using Runner = std::function<void(const CommandEnvelope& envelope, ReplyFn reply)>;

    /// WS-241: otra orden que también espera a los servicios del sistema (control.devices y control.setDevice abren
    /// CoreMIDI). Si ya hay un calentamiento en marcha, o `job` no está vacío (y entonces lo lanza en su hilo), se
    /// queda la orden en la misma cola que las de audio (se conserva el orden de llegada), `run` la atiende en pump()
    /// al terminar y devuelve true. Si no, false: el llamante la atiende ya. reset() contesta también a éstas.
    /// @thread main @owner toma `reply` si devuelve true @blocking no
    bool holdUntilWarm(const CommandEnvelope& envelope, ReplyFn& reply, WarmUp job, Runner run);

    /// WS-025 (b), `audio.resetXruns`: pone a cero los contadores del AudioEngine si ya existe. Devuelve false (sin
    /// efecto) cuando aún no hay motor de audio; abrir el dispositivo desde el motor es de WS-056.
    /// @thread main @owner sin transferencia @blocking no
    bool resetCounters();

    /// Suelta el AudioEngine (Engine::stop()). WS-241: las órdenes que esperaban al calentamiento se contestan en el
    /// acto con `engine.busy` (details.reason = "engineStopping"); el hilo de calentamiento no se espera: termina solo
    /// y libera su estado compartido. @thread main @owner sin transferencia @blocking sí (sonda en curso)
    void reset();

private:
    /// WS-241: estado que comparten main y el hilo de calentamiento (el hilo va suelto: vive lo que tarde el trabajo).
    struct WarmState;
    struct Waiting
    {
        CommandEnvelope envelope;
        ReplyFn reply;
        Runner run; ///< vacío = orden de audio (dispatch)
    };

    AudioEngine& engine();
    void dispatch(const CommandEnvelope& envelope, ReplyFn reply);
    bool startWarmUp();            ///< true si quedó un calentamiento en marcha
    bool launchWarmUp(WarmUp job); ///< lanza `job` en su hilo; false si no se pudo crear el hilo
    void failWaiting();
    void listDevices(const AudioListDevices& command, std::uint64_t requestId, ReplyFn reply);
    void describeDevice(const AudioDescribeDevice& command, std::uint64_t requestId, ReplyFn reply);

    EngineFactory factory_;
    std::function<std::uint64_t()> revision_;
    WarmUpProvider warmUp_;              ///< WS-241
    std::shared_ptr<WarmState> warming_; ///< WS-241: no nulo mientras corre el calentamiento
    std::vector<Waiting> waiting_;       ///< WS-241: órdenes en espera, en orden de llegada
    bool warmed_ = false;                ///< WS-241: ya no hace falta calentar para crear el AudioEngine
    std::unique_ptr<AudioEngine> engine_;
};
} // namespace backlinedsp
