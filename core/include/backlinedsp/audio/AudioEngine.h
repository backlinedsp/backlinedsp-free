#pragma once

// Dispositivo de audio y callback (WS-010). La implementación usa juce::AudioDeviceManager en core/src/audio; la
// interfaz no expone JUCE para que UI, CLI y tests no lo arrastren. Un único AudioEngine por proceso motor.

#include "backlinedsp/audio/AudioBlock.h"
#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/audio/Meters.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
/// Tiempo que open() mide la cadencia real de callbacks antes de dar el dispositivo por bueno (SPIKE-juce-host,
/// riesgo 1: WASAPI acepta buffers que el driver no cumple). Ajustar tras WS-003 con la interfaz USB.
inline constexpr int kCadenceProbeMs = 1500;

/// Tiempo máximo de probeAsync() (WS-022). En esta máquina describir un dispositivo tarda como mucho 1,5-1,8 s (WASAPI
/// exclusivo, par entrada + salida) y 0,1-0,3 s por driver ASIO: margen de
/// más de 3 veces para drivers lentos. Ajustar tras WS-003 con la Volt.
inline constexpr int kProbeTimeoutMs = 6000;

/// Identificador de una sonda de probeAsync(); 0 = no se lanzó. @thread any @owner valor @blocking rt
using ProbeId = std::uint64_t;

/// Resultado de una sonda (WS-022). @thread any @owner valor @blocking no
enum class ProbeStatus : std::uint8_t
{
    Ok,      ///< `description` válida (puede traer warnings)
    Failed,  ///< `description.error` dice por qué
    TimedOut ///< pasó kProbeTimeoutMs; si el driver contesta después, se descarta
};

/// Lo que recibe el callback de probeAsync(). @thread main @owner valor @blocking no
struct DeviceProbeResult
{
    ProbeId id = 0;
    ProbeStatus status = ProbeStatus::Failed;
    AudioDeviceDescription description;
    double elapsedMs = 0.0; ///< desde probeAsync() hasta la entrega
};

/// Callback de probeAsync(). @thread main @owner el motor lo guarda hasta llamarlo (una vez) o cancelarlo @blocking no
using DeviceProbeCallback = std::function<void(const DeviceProbeResult&)>;

/// Formato con el que se prepara el renderer. @thread main @owner valor @blocking no
struct RenderSpec
{
    double sampleRate = 0.0;
    int maxBlockSize = 0;
    int numInputs = 0;  ///< canales físicos de entrada del dispositivo
    int numOutputs = 0; ///< canales físicos de salida del dispositivo
};

/// Quien produce el audio de cada bloque. En v1 lo implementa AudioGraph.
/// @thread ver métodos @owner composition root del motor; AudioEngine sólo lo toma prestado @blocking ver métodos
class AudioRenderer
{
public:
    virtual ~AudioRenderer() = default;

    /// Reserva todo lo que render() vaya a necesitar. AudioEngine la llama con el callback parado.
    /// @thread main @owner sin transferencia @blocking sí (asigna y prepara plugins)
    virtual void prepareToRender(const RenderSpec& spec) = 0;

    /// Procesa un bloque. Prohibido asignar, bloquear, hacer E/S, loguear de forma síncrona o lanzar excepciones.
    /// @thread audio @owner `block` prestado durante la llamada @blocking rt
    virtual void render(const DeviceBlock& block) noexcept = 0;

    /// Libera lo reservado en prepareToRender(); callback parado. @thread main @owner sin transferencia @blocking sí
    virtual void releaseRender() = 0;
};

/// Avisos del motor de audio: dispositivo perdido o recuperado, cambio de formato, error.
/// @thread main @owner quien llama a AudioEngine::setListener() (debe vivir más que el registro) @blocking no
class AudioEngineListener
{
public:
    virtual ~AudioEngineListener() = default;

    /// Nuevo estado. Llega a main aunque el driver avise desde otro hilo.
    /// @thread main @owner `status` prestado durante la llamada @blocking no
    virtual void audioEngineStatusChanged(const AudioEngineStatus& status) = 0;
};

/// Resultado de AudioEngine::open(). @thread main @owner valor @blocking no
struct OpenResult
{
    bool ok = false;
    std::string error;
    AudioEngineStatus status;
    /// WS-334 (3a): `error` con forma (JSON de `{"code", "args"}`); vacío = sin forma. Último miembro: hay
    /// inicializaciones posicionales.
    std::string errorCause;
};

/// Dispositivo + callback + medidores físicos + xruns.
/// Si el driver desaparece, pasa a DeviceLost, avisa al listener y reintenta abrir la misma configuración; el grafo y
/// los plugins siguen preparados.
/// @thread main salvo lo indicado @owner composition root del motor @blocking ver métodos
class AudioEngine
{
public:
    virtual ~AudioEngine() = default;

    /// Backends disponibles en este SO y build ("ASIO" sólo con JUCE_ASIO=1).
    /// @thread main @owner devuelve una copia @blocking sí (inicializa backends la primera vez)
    virtual std::vector<std::string> listBackends() = 0;

    /// Dispositivos de un backend con canales, tasas y buffers. Desde WS-022 rellena isInput/isOutput/error, describe
    /// ASIO sin buffers ni stream y va serializada con el resto de enumeraciones del proceso.
    /// @thread main @owner devuelve una copia @blocking sí (ASIO carga cada driver; WASAPI exclusivo, segundos)
    virtual std::vector<AudioDeviceInfo> listDevices(std::string_view backend) = 0;

    // --- WS-022 ---------------------------------------------------------------------------------------------------
    // Las implementaciones por defecto (AudioEngine.cpp) mantienen compilando a quien implemente la interfaz.

    /// Nombres de entradas y salidas de un backend sin crear dispositivos ni cargar drivers. Backend inexistente =
    /// `backend` vacío en el resultado. Por defecto se deriva de listDevices().
    /// @thread main @owner devuelve una copia @blocking sí (reescanea el backend; milisegundos)
    virtual AudioBackendDevices listDeviceNames(std::string_view backend);

    /// Canales con nombre, tasas y buffers del par entrada/salida de `setup` sin abrir el stream: ASIO lee los
    /// metadatos del driver (sin createBuffers ni start), WASAPI y DirectSound crean el objeto de dispositivo. Si el
    /// backend o un dispositivo no existen en esta máquina describe el del sistema y lo avisa en `warnings` (ADR-0004).
    /// El dispositivo abierto se describe con lo que ya tiene el motor. Por defecto: error "no disponible".
    /// @thread main @owner devuelve una copia @blocking sí (ASIO 0,1-0,3 s por driver; WASAPI exclusivo 0,2-1,8 s)
    virtual AudioDeviceDescription describeDevice(const AudioDeviceSetup& setup);

    /// describeDevice() en el hilo de dispositivos del motor; vuelve de inmediato. `callback` se llama una sola vez, en
    /// main y dentro de pumpProbes(): con la descripción, con el error o con TimedOut si el driver pasa kProbeTimeoutMs
    /// sin responder. Las sondas se atienden en orden; las que esperan detrás de un driver colgado vencen a los
    /// kProbeTimeoutMs de pedirlas. Por defecto devuelve 0 y no llama nunca.
    /// @thread main @owner toma `callback` @blocking no
    virtual ProbeId probeAsync(const AudioDeviceSetup& setup, DeviceProbeCallback callback);

    /// Cancela una sonda: su callback ya no se llamará. false si ya se entregó o no existe.
    /// @thread main @owner sin transferencia @blocking no
    virtual bool cancelProbe(ProbeId id);

    /// Entrega las sondas terminadas o vencidas llamando a sus callbacks; devuelve cuántas. El dueño la llama desde
    /// main cada pocos milisegundos (EngineImpl::pump); el motor no usa temporizadores de JUCE para esto.
    /// @thread main @owner sin transferencia @blocking no (sólo lo que hagan los callbacks)
    virtual std::size_t pumpProbes();
    // --- fin WS-022 -----------------------------------------------------------------------------------------------

    /// Abre (o reabre) el dispositivo, llama a prepareToRender() del renderer, arranca el callback y mide la cadencia
    /// durante kCadenceProbeMs. Si el driver no cumple el buffer pedido, prueba el siguiente tamaño mayor o devuelve
    /// error; el resultado queda en effectiveBufferSize. Publica Starting mientras tanto.
    /// @thread main o hilo de dispositivos del AudioHost (WS-060 b: con el candado de enumeración; nunca dos a la vez)
    /// @owner sin transferencia @blocking sí (WASAPI exclusivo: 1,2-3,5 s medidos, más la medida)
    virtual OpenResult open(const AudioDeviceSetup& setup) = 0;

    /// Para el callback, espera a que termine el bloque en curso, llama a releaseRender() y cierra el dispositivo.
    /// @thread main o hilo de dispositivos del AudioHost (WS-060 b: con el candado de enumeración) @owner sin
    /// transferencia @blocking sí (hasta un bloque más el cierre del driver)
    virtual void close() = 0;

    /// Fija el renderer. Con el dispositivo abierto: para el callback, prepara el nuevo y lo rearranca.
    /// @thread main @owner no toma la propiedad; `renderer` debe vivir hasta setRenderer(nullptr) o close()
    /// @blocking sí (hasta un bloque)
    virtual void setRenderer(AudioRenderer* renderer) = 0;

    /// Estado actual (contadores leídos de atómicos). @thread main @owner devuelve una copia @blocking no
    virtual AudioEngineStatus status() const = 0;

    /// Pone a cero overruns y la referencia de driverXruns. @thread main @owner sin transferencia @blocking no
    virtual void resetCounters() = 0;

    /// WS-153: añade a `out` los cortes de audio clasificados desde la llamada anterior (de más antiguo a más reciente)
    /// y devuelve cuántos. Un xrun del driver sale cuando pasa su ventana de fusión (250 ms) sin ningún corte del
    /// callback al que unirse. Por defecto, ninguno (motores sin clasificación).
    /// @thread main @owner copia en `out` @blocking no
    virtual std::size_t takeXrunCuts(std::vector<XrunCut>& out);

    /// Registra el listener (nullptr = ninguno). @thread main @owner no toma la propiedad @blocking no
    virtual void setListener(AudioEngineListener* listener) = 0;

    /// Medidores de entradas y salidas físicas.
    /// @thread main @owner referencia prestada, válida mientras viva el motor @blocking no
    virtual MeterSource& physicalMeters() = 0;

    /// ¿El backend abierto tiene panel de control propio (ASIO)? @thread main @owner sin transferencia @blocking no
    virtual bool hasControlPanel() const = 0;

    /// Abre el panel del driver; al cerrarlo, el motor reabre si cambió el formato.
    /// @thread main @owner sin transferencia @blocking sí (diálogo modal del driver)
    virtual void showControlPanel() = 0;
};

/// Crea la implementación JUCE (WS-010). @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<AudioEngine> createAudioEngine();
} // namespace backlinedsp
