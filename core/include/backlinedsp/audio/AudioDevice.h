#pragma once

// Datos de dispositivo de audio: lo que se lista, lo que se pide al abrir y el estado que se publica. Sólo tipos
// estándar: los usan la UI, la CLI y el protocolo sin arrastrar JUCE.

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Dispositivo disponible en un backend ("ASIO", "Windows Audio (Exclusive Mode)", "CoreAudio"…).
/// @thread any @owner valor @blocking no
struct AudioDeviceInfo
{
    std::string backend;
    std::string name;
    std::vector<std::string> inputNames;  ///< nombre de cada canal físico de entrada
    std::vector<std::string> outputNames; ///< nombre de cada canal físico de salida
    std::vector<double> sampleRates;
    std::vector<int> bufferSizes;
    double defaultSampleRate = 0.0;
    int defaultBufferSize = 0;
    // --- WS-022 (campos nuevos; con sus valores por defecto el código anterior se comporta igual) ---
    /// El backend lo lista como entrada / como salida. false y false = no se sabe: deducirlo de inputNames/outputNames.
    bool isInput = false;
    bool isOutput = false;
    std::string error; ///< no se pudo describir (p. ej. driver ASIO sin su interfaz conectada); vacío = descrito
    /// WS-334 (3a): `error` con forma, como JSON de la causa `{"code", "args"}` (`engine.cause.*`); vacío = sin forma
    /// (texto de un driver o del sistema: el cliente enseña `error`).
    std::string errorCause;
};

/// Configuración pedida al abrir. Canales físicos numerados desde 1 (ADR-0004). Canales vacíos = los dos primeros del
/// dispositivo (uno si es mono). Hasta WS-022 vacío significaba "todos" y la Realtek, que anuncia 64 salidas en WASAPI
/// compartido, no abría (WS-010, propuesta 1 aprobada).
/// @thread any @owner valor @blocking no
struct AudioDeviceSetup
{
    std::string backend;
    std::string inputDevice; ///< en ASIO, igual que outputDevice
    std::string outputDevice;
    double sampleRate = 48000.0;
    int bufferSize = 64;
    std::vector<int> inputChannels;
    std::vector<int> outputChannels;
};

/// Nombres de entradas y salidas de un backend, sin crear dispositivos ni cargar drivers (WS-022). En WASAPI y
/// DirectSound son listas distintas ("Altavoces (...)" sólo sale, "Micrófono (...)" sólo entra); en ASIO y CoreAudio el
/// mismo nombre aparece en las dos.
/// @thread any @owner valor @blocking no
struct AudioBackendDevices
{
    std::string backend;
    bool separateInputsAndOutputs = false; ///< entrada y salida pueden ser dispositivos distintos
    std::vector<std::string> inputs;
    std::vector<std::string> outputs;
    std::string defaultInput; ///< el del sistema; vacío si el backend no tiene (ASIO) o no hay entradas
    std::string defaultOutput;
};

/// Cómo se obtuvo una AudioDeviceDescription (WS-022). @thread any @owner valor @blocking no
enum class DescribeMethod : std::uint8_t
{
    None,         ///< no se pudo describir (ver AudioDeviceDescription::error)
    DriverQuery,  ///< metadatos del driver sin buffers ni stream (ASIO): no toca el audio de otras apps
    DeviceObject, ///< objeto de dispositivo sin abrir el stream (WASAPI, DirectSound, CoreAudio)
    OpenDevice    ///< el dispositivo que el motor tiene abierto ahora (no se crea otro)
};

/// Lo que ofrece un par entrada/salida sin abrir el stream (WS-022). Canales físicos desde 1 (ADR-0004).
/// @thread any @owner valor @blocking no
struct AudioDeviceDescription
{
    std::string backend;                  ///< el resuelto: si el pedido no existe, el del sistema (ver warnings)
    std::string inputDevice;              ///< resuelto; vacío = sin entrada
    std::string outputDevice;             ///< resuelto; vacío = sin salida
    std::vector<std::string> inputNames;  ///< nombre de cada canal físico de entrada
    std::vector<std::string> outputNames; ///< nombre de cada canal físico de salida
    std::vector<double> sampleRates;      ///< las que admiten entrada y salida a la vez
    std::vector<int> bufferSizes;
    double defaultSampleRate = 0.0;
    int defaultBufferSize = 0;
    double currentSampleRate = 0.0;         ///< la del driver ahora, si la informa (ASIO); 0 = no se sabe
    std::vector<int> defaultInputChannels;  ///< los dos primeros de entrada (uno si es mono; vacío si no hay)
    std::vector<int> defaultOutputChannels; ///< los dos primeros de salida
    DescribeMethod method = DescribeMethod::None;
    std::vector<std::string> warnings; ///< p. ej. "no existe la salida 'X' en esta máquina: se usa 'Y'" (ADR-0004)
    /// WS-334 (fase 4): la causa con forma de cada aviso (JSON de `{"code", "args"}`), en el mismo orden y del mismo
    /// tamaño que `warnings`; vacío = ese aviso no tiene forma.
    std::vector<std::string> warningCauses;
    std::string error;      ///< vacío = descrito
    std::string errorCause; ///< WS-334 (3a): `error` con forma (JSON de `{"code", "args"}`); vacío = sin forma
    double elapsedMs = 0.0; ///< lo que tardó la descripción
};

/// Estado del dispositivo. @thread any @owner valor @blocking rt
enum class EngineState : std::uint8_t
{
    Closed,     ///< sin dispositivo abierto
    Starting,   ///< abriendo el dispositivo (WASAPI exclusivo tarda 1,2-3,5 s: SPIKE-juce-host, SPIKE-ipc)
    Running,    ///< callback activo
    DeviceLost, ///< el driver desapareció o se reinició; el motor reintenta abrir la misma configuración
    Error       ///< no se pudo abrir; ver AudioEngineStatus::lastError
};

/// Estado publicado del motor de audio (pantalla I/O WS-034, barra superior y `state.full.engine`).
/// @thread any @owner valor (copia) @blocking no
struct AudioEngineStatus
{
    EngineState state = EngineState::Closed;
    std::string backend;
    std::string deviceName;
    double sampleRate = 0.0;
    int bufferSize = 0;            ///< buffer pedido y aceptado por el driver
    int effectiveBufferSize = 0;   ///< buffer deducido de la cadencia medida (el driver puede no cumplir el pedido)
    float measuredPeriodMs = 0.0f; ///< periodo medio entre callbacks medido tras abrir
    int numInputs = 0;
    int numOutputs = 0;
    int inputLatencySamples = 0;    ///< informada por el driver
    int outputLatencySamples = 0;   ///< informada por el driver
    std::uint64_t driverXruns = 0;  ///< contador del driver cuando lo ofrece (ASIO, CoreAudio); 0 si no
    std::uint64_t overruns = 0;     ///< bloques en que el callback tardó más que el periodo del buffer
    std::uint64_t callbackGaps = 0; ///< huecos entre callbacks de más de 2 periodos (definición de xrun de WS-003)
    float cpuLoad = 0.0f;           ///< tiempo de callback / periodo, suavizado; 0..1 (puede pasar de 1)
    std::string lastError;
    std::string lastErrorCause; ///< WS-334 (3a): `lastError` con forma (JSON de `{"code", "args"}`); vacío = sin forma
    // --- WS-112: para atribuir saltos y xruns (medidos en el callback con el reloj monotónico) ---
    std::int64_t maxGapNs = 0;       ///< mayor intervalo entre inicios de callback en el último segundo completo
    std::int64_t maxCallbackNs = 0;  ///< callback más largo en el último segundo completo
    std::int64_t peakGapNs = 0;      ///< mayor intervalo entre callbacks desde la apertura o resetCounters()
    std::int64_t peakCallbackNs = 0; ///< callback más largo desde la apertura o resetCounters()
    // --- WS-153: cortes de audio clasificados (los tres de arriba no cambian: siguen contando en bruto). Desde la
    // apertura o resetCounters(). Total que enseñan las interfaces = overloads + lateCallbacks + driverCuts. Un hueco
    // que sigue a una sobrecarga es su consecuencia y no cuenta, salvo que, quitando lo que duró ese callback, la
    // espera pase de 2 periodos: entonces cuenta como tardío (o interrupción si pasa de 1 s).
    std::uint64_t overloads = 0;     ///< callbacks más largos que su periodo fuera de la ventana de gracia
    std::uint64_t lateCallbacks = 0; ///< huecos > 2 periodos y <= 1 s fuera de la gracia (ver la regla de arriba)
    std::uint64_t driverCuts = 0;    ///< cortes del driver (sucesos) sin corte del callback, fuera de la gracia
    std::uint64_t startupXruns =
        0; ///< sobrecargas, huecos y cortes del driver en la gracia de cada arranque del stream
    std::uint64_t interruptions = 0; ///< huecos > 1 s (también dentro de la gracia), salvo los de una sobrecarga
    /// WS-153 (QA): cortes que no llegaron al historial desde que se creó el motor: cola del callback llena, tope de
    /// pendientes en main o cortes reales sin entregar al reabrir o cerrar (nunca los de la sonda de apertura, que por
    /// diseño no cuentan). No baja. No se publica en el estado: va al informe de diagnóstico y a `audio.xrunLog`
    /// (`droppedEvents`).
    std::uint64_t lostXruns = 0;
};

/// WS-153: cortes de audio que cuentan las interfaces: sobrecargas + llamadas tardías + xruns del driver no fundidos.
/// Sin los de arranque ni las interrupciones. @thread any @owner valor @blocking rt
[[nodiscard]] inline std::uint64_t xrunTotal(const AudioEngineStatus& status) noexcept
{
    return status.overloads + status.lateCallbacks + status.driverCuts;
}

/// WS-153: clase de un corte de audio. @thread any @owner valor @blocking rt
enum class XrunKind : std::uint8_t
{
    Overload,    ///< el callback tardó más que su periodo (proceso del host y plugins, o el hilo expulsado dentro)
    Late,        ///< el sistema llamó tarde: hueco > 2 periodos y <= 1 s; tras una sobrecarga, sólo si la espera sin
                 ///< contar ese callback pasa de 2 periodos
    Driver,      ///< el driver avisó de un corte que no coincide con ninguno del callback
    Startup,     ///< sobrecarga, llamada tardía o corte del driver dentro de la gracia de un arranque del stream
    Interruption ///< hueco > 1 s, también dentro de la gracia, salvo el que deja una sobrecarga (no cuenta)
};

/// WS-153: de qué medida sale el corte. @thread any @owner valor @blocking rt
enum class XrunSource : std::uint8_t
{
    Callback, ///< duración del callback (valueMs = duración)
    Gap,      ///< intervalo entre inicios de callback (valueMs = intervalo)
    Driver    ///< contador del driver (valueMs = 0)
};

/// WS-153: un corte de audio clasificado, tal como lo entrega AudioEngine::takeXrunCuts() a main.
/// @thread main @owner valor @blocking no
struct XrunCut
{
    XrunKind kind = XrunKind::Overload;
    XrunSource source = XrunSource::Callback;
    std::int64_t monotonicNs = 0;     ///< steady_clock al inicio del callback (o al leer el contador del driver)
    std::int64_t wallTimeMs = 0;      ///< hora de pared (system_clock) en ms desde 1970-01-01 UTC
    double valueMs = 0.0;             ///< duración (Callback) o intervalo sin audio (Gap); 0 en Driver
    double periodMs = 0.0;            ///< periodo del bloque (0 en Driver)
    double msSinceStreamStart = -1.0; ///< desde el primer callback del arranque del stream; -1 = no se sabe
    std::uint32_t driverXruns = 0;    ///< xruns del driver fundidos en este corte (en Driver: cuántos)
};
} // namespace backlinedsp
