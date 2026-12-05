#pragma once

// WS-159 (fase a): muestreador de procesos del sistema para el monitor de rendimiento. Sólo informa: nunca cierra,
// suspende ni cambia la prioridad de otro proceso. Por proceso guarda el nombre del ejecutable (nunca la línea de
// órdenes ni la ruta), el pid, el % de CPU sobre el total de la máquina (entre dos muestras), la memoria de trabajo y
// si es el propio BacklineDSP.
//
// Hilo propio de baja prioridad que muestrea cada `intervalMs` (2 s) SÓLO mientras alguien lo pide: arranca con la
// primera petición (request) y se para solo tras `idleStopMs` (10 s) sin peticiones. Sin peticiones no hay hilo y el
// coste es cero. Quien lee (main) recibe una copia de la última muestra bajo un candado corto; nunca espera a la
// lectura del sistema. Nunca se usa desde el hilo de audio. Puro salvo la fuente de datos (ProcessSource), que se
// inyecta: Windows lee NtQuerySystemInformation; en macOS y demás responde «no disponible». No es API pública.

#include <nlohmann/json.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace backlinedsp::procmon
{
/// Contadores acumulados de un proceso en un instante. `cpuTicks` = tiempo de CPU (usuario + núcleo) en las mismas
/// unidades que RawSample::totalTicks. @thread any @owner valor @blocking no
struct RawProcess
{
    std::uint32_t pid = 0;
    std::string name; ///< sólo el nombre del ejecutable
    /// Hora de creación (unidades del sistema). Con el pid identifica al proceso: un pid reutilizado por otro proceso
    /// no hereda el tiempo de CPU del anterior.
    std::uint64_t createTime = 0;
    std::uint64_t cpuTicks = 0;
    std::uint64_t workingSetBytes = 0;
};

/// Una lectura completa del sistema. @thread any @owner valor @blocking no
struct RawSample
{
    std::vector<RawProcess> processes;
    std::uint64_t totalTicks = 0; ///< tiempo de CPU total de la máquina (todos los núcleos) acumulado
    std::uint64_t idleTicks = 0;  ///< de ese total, el tiempo en reposo
    std::uint32_t selfPid = 0;    ///< pid del propio BacklineDSP
};

/// Fuente de datos del sistema. @thread sampler @owner ProcessSampler @blocking sí (llamadas al sistema)
class ProcessSource
{
public:
    virtual ~ProcessSource() = default;
    /// false en los sistemas sin implementación: el muestreador no arranca nunca el hilo.
    [[nodiscard]] virtual bool supported() const = 0;
    /// Lee todos los procesos que el sistema deje ver, sin elevar privilegios. false si la lectura falló.
    virtual bool read(RawSample& out) = 0;
};

/// La fuente propia de este sistema (Windows, o la que responde «no disponible»). @thread any @blocking no
std::unique_ptr<ProcessSource> createPlatformProcessSource();

/// La fuente que usa el motor: la de la plataforma, o la que fijen los tests con setSystemProcessSourceForTests().
/// @thread any @blocking no
std::unique_ptr<ProcessSource> createSystemProcessSource();

/// Sólo para tests: sustituye la fuente de createSystemProcessSource() (vacío = la de la plataforma).
/// @thread main @blocking no
void setSystemProcessSourceForTests(std::function<std::unique_ptr<ProcessSource>()> factory);

/// Orden de la lista que se devuelve (el recorte `top` se aplica después de ordenar).
enum class ProcessSort : std::uint8_t
{
    Cpu,
    Memory
};

/// Un proceso en la lista publicada. @thread any @owner valor @blocking no
struct ProcessInfo
{
    std::string name;
    std::uint32_t pid = 0;
    double cpuPercent = 0.0; ///< sobre el total de la máquina (100 = todos los núcleos)
    double memoryMb = 0.0;
    bool self = false;
};

/// Última muestra. @thread any @owner valor @blocking no
struct ProcessSnapshot
{
    bool supported = false;
    bool warmingUp = true; ///< aún no hay dos muestras: la CPU no se puede calcular
    std::uint64_t sampledAtMs = 0;
    std::int64_t wallTimeMs = 0;
    int intervalMs = 0;
    double cpuTotalPercent = 0.0;
    std::vector<ProcessInfo> processes; ///< por CPU descendente (empate: memoria, pid)
};

/// Reglas del cálculo de CPU entre dos lecturas (puro, para los tests). Los procesos nuevos (sin lectura previa) o
/// con el mismo pid pero otro nombre cuentan 0 en esa muestra. Un proceso se considera propio si su pid es
/// `selfPid` o su ejecutable empieza por «backlinedsp» (la interfaz y el motor son procesos distintos).
/// @thread any @owner valor @blocking no
ProcessSnapshot computeSnapshot(const RawSample& previous, const RawSample& current);

struct ProcessSamplerOptions
{
    std::chrono::milliseconds interval{2000};
    std::chrono::milliseconds idleStop{10'000};
    /// Reloj del motor en ms (el de `pong.clockMs`); vacío = steady_clock desde que se creó el muestreador.
    std::function<std::uint64_t()> clockMs;
    /// Hora de pared en ms desde 1970 UTC; vacío = system_clock.
    std::function<std::int64_t()> wallClockMs;
    /// Baja la prioridad del hilo del muestreador (sí en producción; los tests no lo necesitan).
    bool lowPriority = true;
};

/// @thread main (request, peekTop) · sampler (el hilo propio) @owner EngineImpl @blocking no (candado corto)
class ProcessSampler
{
public:
    ProcessSampler(std::unique_ptr<ProcessSource> source, ProcessSamplerOptions options = {});
    ~ProcessSampler();
    ProcessSampler(const ProcessSampler&) = delete;
    ProcessSampler& operator=(const ProcessSampler&) = delete;

    /// Anota una petición (arranca el hilo si estaba parado) y devuelve la última muestra con los `top` primeros
    /// procesos. Antes de dos muestras, `warmingUp` y lista vacía. Sin soporte no arranca nada.
    /// `sort` elige por qué criterio se ordena y recorta: los `top` que más CPU o los que más memoria usan.
    ProcessSnapshot request(std::size_t top, ProcessSort sort = ProcessSort::Cpu);

    /// Los `count` primeros (nombre y CPU) de la última muestra, o vacío si el muestreador está parado, calentando o
    /// sin soporte. NO cuenta como petición: no mantiene vivo el hilo. Para los cortes del historial.
    std::vector<std::pair<std::string, double>> peekTop(std::size_t count) const;

    /// ¿Hay hilo vivo? (para las medidas y los tests)
    [[nodiscard]] bool running() const;
    /// Muestras completas tomadas desde que se creó (monótono).
    [[nodiscard]] std::uint64_t sampleCount() const;
    /// Duración de la última lectura al sistema, en microsegundos (0 si no hubo ninguna).
    [[nodiscard]] std::uint64_t lastReadMicros() const;

    /// Para el hilo y espera a que termine (el destructor lo llama).
    void stop();

private:
    void threadMain();
    void startLocked(); ///< con `mutex_` tomado

    std::unique_ptr<ProcessSource> source_;
    ProcessSamplerOptions options_;
    std::chrono::steady_clock::time_point created_ = std::chrono::steady_clock::now();

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::thread thread_;
    bool running_ = false; ///< hilo en marcha (false en cuanto decide pararse)
    bool quit_ = false;
    std::chrono::steady_clock::time_point lastRequest_{};
    ProcessSnapshot latest_;
    std::uint64_t samples_ = 0;
    std::uint64_t lastReadMicros_ = 0;
};

/// Forma de `system.processes` en el protocolo. @thread any @owner copia @blocking no
nlohmann::json processSnapshotJson(const ProcessSnapshot& snapshot);

} // namespace backlinedsp::procmon
