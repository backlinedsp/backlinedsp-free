#pragma once

// Lógica pura de la pantalla I/O (WS-034). Sin JUCE: textos, geometría de la matriz de patch y el enumerador de
// dispositivos que corre fuera del hilo de UI. Se prueba con Catch2.

#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace backlinedsp::ui
{
// ---- Textos ---------------------------------------------------------------------------------------------------------

/// Estado del dispositivo en español: "Abriendo...", "En marcha", "Detenido", "Dispositivo perdido", "Error".
[[nodiscard]] std::string engineStateText(EngineState state);

/// Aviso cuando el motor sigue en marcha pero el último audio.setDevice falló y restauró el dispositivo anterior
/// (WS-060 b: `engine.audio.state = running` con `lastError` no vacío). Vacío si no aplica. El motivo sale en el
/// idioma de la interfaz si el motor mandó su causa (`io.lastErrorCause`, WS-334 3b); si no, es el texto del motor o
/// del driver, sin traducir.
[[nodiscard]] std::string restoredDeviceNotice(const IoState& io);
/// "48 kHz", "44,1 kHz", "96 kHz". 0 o negativa: "-".
[[nodiscard]] std::string sampleRateText(double hz);
/// "64 muestras (1,3 ms)" a la tasa dada; sin tasa, sólo las muestras.
[[nodiscard]] std::string bufferText(int frames, double sampleRate);
/// Latencia en ms con coma decimal: "5,3 ms"; 0 = "sin dato".
[[nodiscard]] std::string latencyMsText(float ms);
/// Resultado del loopback: "Sin medir", "Midiendo...", "5,3 ms (254 muestras)", "Sin señal: conecta una salida a una
/// entrada".
[[nodiscard]] std::string loopbackText(const LoopbackResult& result, double sampleRate);
/// WS-054 (b): las tres cifras de un resultado con desglose, como filas (clave, valor): "Total" = "5,3 ms (254
/// muestras)", "Informada por el driver" = "4,0 ms", "Añadida por el host" = "1,3 ms (62 muestras)". Vacío si no hay
/// resultado (`Done`) o el motor no trae desglose.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> loopbackBreakdown(const LoopbackResult& result,
                                                                                 double sampleRate);
/// WS-054 (b): motivo del botón de loopback deshabilitado en modo SHOW.
[[nodiscard]] std::string loopbackShowText();
/// "1  Input 1" (número desde 1 + nombre del driver si lo hay).
[[nodiscard]] std::string physicalLabel(const std::vector<std::string>& names, int physical);
/// Mensaje fijo de la pantalla con el modo SHOW activo.
[[nodiscard]] std::string showLockedText();
/// WS-034 (b): el error de un dispositivo, en corto para la fila de la lista. Un driver ASIO sin su interfaz ("No
/// device is connected to the PC.") sale como "desconectada"; cualquier otro error, como "con error". Sin error: "".
[[nodiscard]] std::string deviceErrorText(const std::string& error, const std::string& errorCause = {});
/// WS-312: el error de un dispositivo es el de un driver ASIO sin su interfaz (el mismo criterio de `deviceErrorText`,
/// sin pasar por el texto traducido). Analiza el texto del motor o del driver, nunca uno ya traducido.
/// WS-334 (4c, R7 de la 3b): si el motor manda la causa (`errorCause`, JSON de `{"code","args"}`) y es
/// `asio.initFailed` (con o sin `detail`), es «desconectado» sin mirar el texto; sin causa, o con otra, decide el texto
/// como siempre (los mismos casos que antes: el texto de esa causa en español ya trae «desconectada»).
[[nodiscard]] bool deviceErrorIsDisconnected(const std::string& error, const std::string& errorCause = {});
/// WS-034 (b): resumen de lo que ofrece un dispositivo ya descrito: "2 ent / 2 sal" o, si hay error, `deviceErrorText`.
/// Sin descripción (sólo el nombre): "".
[[nodiscard]] std::string deviceSummaryText(const AudioDeviceInfo& device);

// ---- Patch ----------------------------------------------------------------------------------------------------------

[[nodiscard]] bool patchHas(const ChannelView& channel, int physical, bool input) noexcept;
/// Cuántos canales físicos de `names` no están asignados a ningún canal (para el resumen "libres").
[[nodiscard]] int unassignedPhysicalCount(const RackState& state, bool input) noexcept;

/// Geometría de una matriz de patch: filas = canales físicos (numerados desde 1), columnas = canales del rack.
struct PatchGeometry
{
    int rowHeaderWidth = 0;
    int columnHeaderHeight = 0;
    int cellWidth = 0;
    int cellHeight = 0;
    int rows = 0;    ///< canales físicos
    int columns = 0; ///< canales del rack

    [[nodiscard]] int totalWidth() const noexcept
    {
        return rowHeaderWidth + columns * cellWidth;
    }
    [[nodiscard]] int totalHeight() const noexcept
    {
        return columnHeaderHeight + rows * cellHeight;
    }
};

struct PatchHit
{
    int physical = 0; ///< desde 1
    int column = 0;   ///< índice 0.. del canal del rack
    friend bool operator==(const PatchHit&, const PatchHit&) = default;
};

/// Celda bajo (x, y) en coordenadas de la matriz; nullopt fuera de las celdas (cabeceras incluidas).
[[nodiscard]] std::optional<PatchHit> hitTestPatch(const PatchGeometry& g, int x, int y) noexcept;

// ---- Protocolo: de la pantalla a audio.setDevice (WS-034 b)
// -----------------------------------------------------------

/// `audio.setDevice` para la entrada y la salida ya elegidas y la tasa y el buffer pedidos. Entrada y salida van por
/// separado (en ASIO y CoreAudio son el mismo nombre). Canales vacíos: los dos primeros de cada lado (WS-022). Si `io`
/// sólo trae `deviceName` (estado de un motor anterior a WS-022), ese nombre vale para los dos lados.
[[nodiscard]] AudioDeviceSetup makeSetDeviceSetup(const IoState& io, double sampleRate, int bufferSize);
/// Lo mismo a partir de una descripción: conserva la tasa y el buffer actuales si el par los ofrece; si no, los
/// defectos del par y, en último caso, el primero de la lista.
[[nodiscard]] AudioDeviceSetup makeSetupFromDescription(const AudioDeviceDescription& description,
                                                        double currentSampleRate, int currentBufferSize);

// ---- Enumeración de dispositivos ------------------------------------------------------------------------------------

/// Lo que el enumerador necesita del AudioEngine (WS-010, WS-022): sólo listar y describir, nunca abrir.
class IDeviceLister
{
public:
    virtual ~IDeviceLister() = default;
    virtual std::vector<std::string> listBackends() = 0;
    /// Nombres de entradas y salidas de un tipo sin cargar drivers (`AudioEngine::listDeviceNames`).
    virtual AudioBackendDevices listDeviceNames(std::string_view backend) = 0;
    /// Canales, tasas y buffers de un par entrada/salida sin abrir el stream (`AudioEngine::describeDevice`). Debe
    /// volver como mucho en `kProbeTimeoutMs`; el enumerador real lo cumple con `probeAsync`.
    virtual AudioDeviceDescription describe(const AudioDeviceSetup& setup) = 0;
    /// true: al cerrar la aplicación el enumerador no se destruye (se deja al sistema operativo).
    [[nodiscard]] virtual bool leakOnShutdown() const noexcept
    {
        return false;
    }
};

/// Lo que se ha descubierto hasta ahora, por tipo.
struct DeviceCatalog
{
    struct Entry
    {
        std::string backend;
        bool scanned = false;  ///< ya se listaron sus nombres
        bool separate = false; ///< entrada y salida pueden ser dispositivos distintos (WASAPI, DirectSound)
        std::vector<std::string> inputs;
        std::vector<std::string> outputs;
        std::string defaultInput; ///< el del sistema; vacío si el tipo no tiene (ASIO)
        std::string defaultOutput;
        /// Cada nombre una vez, con `isInput`/`isOutput`. Los canales, tasas, buffers y `error` sólo si se pidió el
        /// detalle.
        std::vector<AudioDeviceInfo> devices;
        int described = 0;     ///< cuántos de `devices` ya traen detalle (progreso de "Ver detalle")
        bool detailed = false; ///< el detalle de todos acabó

        [[nodiscard]] const AudioDeviceInfo* findDevice(std::string_view name) const noexcept;
    };
    std::vector<Entry> entries;
    std::string error;

    [[nodiscard]] const Entry* find(std::string_view backend) const noexcept;
};

/// Fase de una descripción pedida con `DeviceScanner::describe`.
enum class DescribeStatus : std::uint8_t
{
    Idle,    ///< nada pedido (o cancelado)
    Pending, ///< "buscando...": el hilo de trabajo la está haciendo
    Ok,      ///< `description` válida
    Failed,  ///< `message` dice por qué (p. ej. el driver ASIO no tiene su interfaz conectada)
    TimedOut ///< pasó el plazo (kProbeTimeoutMs) sin respuesta; si el driver contesta después, se descarta
};

struct DescribeState
{
    std::uint64_t id = 0; ///< 0 = nunca se pidió
    DescribeStatus status = DescribeStatus::Idle;
    AudioDeviceSetup setup;
    AudioDeviceDescription description;
    std::string message; ///< Failed/TimedOut: motivo, en el idioma de la interfaz (lo compone `describeState()`)
};

/// Enumera tipos y dispositivos en un hilo propio, un tipo cada vez, y publica el resultado parcial tras cada uno; con
/// el mismo hilo describe pares entrada/salida bajo demanda. La UI nunca espera: "buscando..." y sigue respondiendo. El
/// hilo de trabajo es único y persistente: crea el enumerador la primera vez y lo reutiliza hasta destruir el
/// DeviceScanner. Ninguna instancia del motor se comparte entre hilos. Desde WS-022 listar ASIO no carga drivers ni
/// cae: ya no hay tipos diferidos.
class DeviceScanner
{
public:
    using Factory = std::function<std::unique_ptr<IDeviceLister>()>;

    explicit DeviceScanner(Factory factory);
    ~DeviceScanner(); ///< pide al hilo que termine y lo espera (acotado por lo que esté haciendo)

    DeviceScanner(const DeviceScanner&) = delete;
    DeviceScanner& operator=(const DeviceScanner&) = delete;

    /// Lanza la lista de nombres de todos los tipos y vuelve de inmediato. false si ya hay una búsqueda en curso.
    bool start();
    /// Describe, uno a uno, los dispositivos de un tipo (canales, tasas, buffers y `error`). Conserva el resto del
    /// catálogo. false si ya hay una búsqueda en curso o el tipo no está en el catálogo.
    bool scanDetail(std::string_view backend);
    [[nodiscard]] bool scanning() const noexcept
    {
        return scanning_.load(std::memory_order_acquire);
    }
    /// Número de publicaciones; la UI compara con el último visto para saber si hay algo nuevo.
    [[nodiscard]] std::uint64_t revision() const noexcept
    {
        return revision_.load(std::memory_order_acquire);
    }
    /// Copia del resultado actual (parcial mientras `scanning()`).
    [[nodiscard]] DeviceCatalog catalog() const;
    /// Tipo que se está enumerando ahora (vacío si ninguno).
    [[nodiscard]] std::string currentBackend() const;

    /// Describe un par entrada/salida y vuelve de inmediato con su id. Sustituye a la descripción anterior: si seguía
    /// pendiente, su respuesta se descarta. Se atiende en el mismo hilo, después de la búsqueda si hay una en marcha.
    std::uint64_t describe(const AudioDeviceSetup& setup);
    /// Anula la descripción pedida: su respuesta, si llega, se descarta. El estado vuelve a Idle.
    void cancelDescribe();
    /// Estado de la última descripción. Convierte en TimedOut la que lleve pendiente más que `probeTimeoutMs()`.
    [[nodiscard]] DescribeState describeState();
    /// Plazo de una descripción. Por defecto `kProbeTimeoutMs`; las pruebas lo acortan.
    void setProbeTimeoutMs(int ms) noexcept
    {
        probeTimeoutMs_.store(ms, std::memory_order_release);
    }
    [[nodiscard]] int probeTimeoutMs() const noexcept
    {
        return probeTimeoutMs_.load(std::memory_order_acquire);
    }

private:
    struct Request
    {
        bool detail = false;
        std::string name; ///< detail: el tipo
    };
    bool enqueue(Request request, bool clearCatalog);
    void workerLoop();
    void scanOnce(IDeviceLister* lister, const Request& request);
    void scanNames(IDeviceLister& lister, const std::string& backend);
    void scanDetailOf(IDeviceLister& lister, const std::string& backend);
    void runDescribe(IDeviceLister* lister, std::uint64_t id, const AudioDeviceSetup& setup);
    void publish(const std::function<void()>& mutate);

    /// WS-312: el hilo de trabajo no traduce (la biblioteca de textos es del hilo de la interfaz). Anota qué ha fallado
    /// y `catalog()` / `describeState()`, que se llaman desde la interfaz, componen el texto.
    enum class ScanProblem : std::uint8_t
    {
        None,
        NoLister,
        Failed, ///< con el texto de la excepción en `scanProblemDetail_`
        Unknown
    };
    enum class DescribeProblem : std::uint8_t
    {
        None,
        TimedOut,
        Disconnected,
        Failed,
        NoLister,
        Unknown
    };
    struct DescribeFailure
    {
        DescribeProblem kind = DescribeProblem::None;
        std::string detail; ///< el texto del motor o del driver, sin traducir
        int timeoutMs = 0;
        std::string
            cause; ///< WS-334 (3b): `detail` con forma (JSON `{"code","args"}`); vacío = sin forma. Sólo para mostrar
    };

    Factory factory_;
    Request request_;
    std::thread worker_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool requested_ = false; ///< hay una búsqueda pendiente (protegido por mutex_)
    bool quit_ = false;      ///< protegido por mutex_
    DeviceCatalog catalog_;
    std::string currentBackend_;
    ScanProblem scanProblem_ = ScanProblem::None;           ///< protegido por mutex_
    std::string scanProblemDetail_;                         ///< protegido por mutex_
    DescribeFailure describeFailure_;                       ///< protegido por mutex_
    DescribeState describe_;                                ///< protegido por mutex_
    bool describeRequested_ = false;                        ///< protegido por mutex_
    std::chrono::steady_clock::time_point describeStarted_; ///< protegido por mutex_
    std::atomic<bool> scanning_{false};
    std::atomic<std::uint64_t> revision_{0};
    std::atomic<int> probeTimeoutMs_;
};

/// Enumerador real sobre el AudioEngine de core (WS-010, WS-022). Crea el motor en el hilo que lo llama y sólo lista y
/// describe.
[[nodiscard]] std::unique_ptr<IDeviceLister> makeAudioEngineLister();
/// Enumerador de la aplicación: el real.
[[nodiscard]] std::shared_ptr<DeviceScanner> makeDeviceScanner();
} // namespace backlinedsp::ui
