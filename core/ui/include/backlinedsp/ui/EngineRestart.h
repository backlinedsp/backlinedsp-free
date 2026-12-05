#pragma once

// WS-198 (c2): «Reiniciar el motor» del aviso V4 (el motor en marcha es de otra versión que la aplicación). La
// secuencia está separada de AppRoot para probarla con un motor real EN PROCESO y un lanzador inyectado: guarda la
// sesión abierta y pide `engine.shutdown {save, onlyIfLastUi}`, espera a que el motor suelte `engine.lock` y lanza el
// de esta aplicación con LA SESIÓN QUE ESTABA ABIERTA. Corta el audio unos segundos (por eso el aviso pide confirmación
// antes).
//
// Reglas (QA de c2): sólo reinicia el motor de la aplicación (nunca uno ajeno: lo decide quien llama con
// `decideOwnership`); nunca para un motor que usa otra ventana (`onlyIfLastUi`: contesta `Kept` y no pasa nada); nunca
// pierde cambios (si el guardado falla, el motor no se para).
//
// NO bloquea el hilo de la ventana: `AsyncRestart` hace la petición de cierre (que espera hasta unos segundos la
// respuesta del motor) en un hilo propio y el resto (mirar el lock y lanzar) lo hace `poll()` desde el hilo principal,
// a golpes de temporizador, sin esperar. Destruirlo no espera al hilo: lo suelta (el hilo sólo toca su propio estado
// compartido).
//
// SEGURIDAD: el lanzador lo pone quien llama. Las pruebas inyectan uno que sólo cuenta; jamás lanzan la aplicación.

#include "backlinedsp/ui/EngineOwnership.h"
#include "backlinedsp/ui/EngineProcess.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace backlinedsp::ui
{
enum class RestartOutcome : std::uint8_t
{
    Restarted,      ///< el motor viejo terminó y el lanzador creó el nuevo
    ShutdownFailed, ///< el motor no aceptó `engine.shutdown` (o no hay motor): no se lanza nada y el motor sigue
                    ///< sonando
    StillRunning,   ///< aceptó el cierre pero no soltó el lock a tiempo: no se lanza otro encima
    LaunchFailed    ///< el viejo terminó pero el lanzador no pudo crear el nuevo (`error` dice por qué)
};

struct RestartSteps
{
    /// Antes de pedir el cierre (hilo principal): quien llama suelta lo que haga falta (en producción, la ventana se
    /// despide del motor con `bye` para que no cuente como «otra ventana»).
    std::function<void()> prepare;
    /// Si el reinicio NO sigue adelante (otra ventana usa el motor, cambios sin guardar, no contestó…): deshace
    /// `prepare` (hilo principal; en producción, la ventana vuelve a conectar).
    std::function<void()> abort;
    /// `engine.shutdown` (en producción, `requestEngineShutdown(save = true, onlyIfLastUi = true)`). Se llama en un
    /// HILO APARTE: no debe tocar JUCE ni capturar nada que muera con la ventana.
    std::function<ShutdownReply()> requestShutdown;
    std::function<bool()> lockHeld; ///< `engine.lock` sigue tomado (en producción, `isEngineLockHeld`); main
    /// Crea el motor nuevo (en producción, el de `EngineProcess` con `--session=<la que estaba abierta>`); main.
    std::function<bool(std::string& error)> launch;
};

struct RestartOptions
{
    std::chrono::milliseconds waitLock = std::chrono::milliseconds(8000); ///< de pedir el cierre a que suelte el lock
    std::chrono::milliseconds waitReconnect =
        std::chrono::milliseconds(8000);                            ///< de lanzar el nuevo a que la ventana lo vea
    std::chrono::milliseconds poll = std::chrono::milliseconds(25); ///< sólo la versión que espera (`restartEngine`)
};

struct RestartReport
{
    RestartOutcome outcome = RestartOutcome::ShutdownFailed;
    ShutdownReply reply = ShutdownReply::NoEngine;
    std::string error; ///< LaunchFailed: por qué; ShutdownFailed sin respuesta a tiempo: «no-answer»
};

/// El reinicio sin bloquear. `start` llama a `prepare`, lanza el hilo de la petición de cierre y vuelve al instante;
/// `poll(nowMs)` (hilo principal, barato, sin esperas) devuelve el resultado cuando lo hay: nullopt = sigue en curso.
/// Un cierre que no llega a tiempo o un lock que no se suelta terminan sin lanzar nada. Con cualquier resultado que no
/// sea `Restarted` llama a `abort` antes de devolverlo. @thread main
class AsyncRestart
{
public:
    AsyncRestart() = default;
    AsyncRestart(const AsyncRestart&) = delete;
    AsyncRestart& operator=(const AsyncRestart&) = delete;
    ~AsyncRestart(); ///< no espera al hilo de la petición: lo suelta (nunca congela la ventana al cerrarse)

    void start(RestartSteps steps, const RestartOptions& options, std::int64_t nowMs);
    [[nodiscard]] bool running() const noexcept
    {
        return running_;
    }
    [[nodiscard]] std::optional<RestartReport> poll(std::int64_t nowMs);
    /// La respuesta del motor que llegó TARDE (después de un `no-answer`), si ya llegó; una sola vez. Nunca espera.
    [[nodiscard]] std::optional<ShutdownReply> lateReply();

private:
    /// Lo único que toca el hilo de la petición. Vive mientras él viva, aunque la ventana ya no exista.
    struct Shared
    {
        std::promise<ShutdownReply> reply;
    };
    void releaseThread(); ///< el hilo ya contestó: se recoge; si no, se suelta sin esperarlo
    RestartSteps steps_;
    RestartOptions options_;
    std::int64_t startedMs_ = 0;
    bool running_ = false;
    std::future<ShutdownReply> future_;
    std::thread thread_;
    std::optional<ShutdownReply> answered_;
};

/// Versión que espera (hasta `waitLock`), para pruebas y herramientas sin ventana. @thread main @blocking sí
RestartReport restartEngine(const RestartSteps& steps, const RestartOptions& options = {});

/// Texto del motivo para el aviso de error (vacío si salió bien).
[[nodiscard]] std::string describeRestartFailure(const RestartReport& report);

/// Lo que la aplicación pone en cada paso de producción (separado de AppRoot para probarlo con un motor real en proceso
/// y un lanzador inyectado).
struct ProductionRestartHooks
{
    std::function<std::filesystem::path()> openSession; ///< la sesión ABIERTA ahora (ruta; vacía = sin ruta)
    std::function<void()> disconnect;                   ///< la ventana se despide del motor (`bye`)
    std::function<void()> reconnect;                    ///< la ventana vuelve a conectar (sigue a un motor relanzado)
    /// Lanza el motor de la aplicación con `--session=<sessionFile>` (vacío = ninguna).
    std::function<bool(const std::filesystem::path& sessionFile, std::string& error)> launch;
    bool onlyIfLastUi = true; ///< nunca se pone a false en producción: otra ventana en uso = `Kept`
};

/// Los pasos de producción: `prepare` = recuerda la sesión abierta y se despide; `requestShutdown` =
/// `requestEngineShutdown(save = true, onlyIfLastUi)`; `lockHeld` = `isEngineLockHeld`; `launch` = lanza con la sesión
/// recordada y vuelve a conectar; `abort` = vuelve a conectar.
[[nodiscard]] RestartSteps makeProductionRestartSteps(ProductionRestartHooks hooks);
} // namespace backlinedsp::ui
