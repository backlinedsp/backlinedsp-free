#pragma once

// Proceso hijo del motor (WS-039 b, ADR-0003 (c)): la app se lanza a sí misma con `--engine`. No bloquea al lanzar;
// la conexión la hace ProtocolRackSource::connectToDiscovered(). Sólo mata (por su handle) el motor que lanzó ella.

#include "backlinedsp/ui/EngineOwnership.h"

#include <juce_core/juce_core.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Pid de esta interfaz (lo que se pasa al motor con `--ui-pid`). @thread any
std::int64_t currentProcessId();

/// Argumentos (sin el ejecutable) con los que la interfaz lanza el motor: `--engine`, `--ui-pid=<uiPid>`,
/// `--ui-relaunch=off` si `relaunchUi` es false y `--session=<ruta>` si hay. Lógica pura: sirve para comprobar el
/// relanzamiento sin lanzar nada. @thread any
std::vector<std::string> engineLaunchArguments(const std::filesystem::path& sessionFile, bool relaunchUi,
                                               std::int64_t uiPid);

class EngineProcess
{
public:
    EngineProcess();
    /// Si el hijo sigue vivo, lo mata (por su handle). Sólo vale en un cierre ordenado: si la interfaz muere sin
    /// ejecutar destructores (abort, acceso inválido, «Finalizar tarea») el hijo queda vivo; eso es deliberado (el
    /// audio sigue) y lo recoge el relanzamiento de WS-198 (el motor vigila el proceso de la interfaz).
    ~EngineProcess();

    EngineProcess(const EngineProcess&) = delete;
    EngineProcess& operator=(const EngineProcess&) = delete;

    /// Lanza `<ejecutable> --engine [--session=...]`. `error` se rellena si no se pudo crear el proceso. No espera al
    /// motor. @thread UI @blocking no (crear el proceso)
    /// WS-110: `token` no vacío se pasa al hijo por la variable de entorno BACKLINEDSP_ENGINE_TOKEN (nunca por la línea
    /// de comandos) y se quita del entorno de la app en cuanto el hijo existe; el motor lo limpia al leerlo.
    /// WS-198 (c1): añade `--ui-pid=<pid de esta interfaz>` para que el motor vigile su proceso. Con `relaunchUi =
    /// false` añade además `--ui-relaunch=off`: el motor vigila pero nunca relanza la app. **Todo test, demo o guion
    /// que lance un motor real pasa `false`** (si el proceso de la prueba muriera, el motor abriría la aplicación con
    /// ventana en el escritorio del usuario); el guardián `[ws198b][guard]` lo comprueba.
    bool launch(const juce::File& executable, const std::filesystem::path& sessionFile, std::string& error,
                const std::string& token = {}, bool relaunchUi = true);

    /// ¿Hay un hijo lanzado por nosotros y vivo? @thread UI
    bool running() const;
    /// Se lanzó un hijo en algún momento (aunque ya haya terminado).
    bool launched() const noexcept
    {
        return launched_;
    }
    /// Código de salida del hijo si ya terminó; -1 si nunca se lanzó o sigue vivo.
    int exitCode() const;
    /// Últimas líneas que escribió el hijo (stdout y stderr): sirve de motivo si murió. @thread cualquiera
    std::string recentOutput() const;

    /// Pide `engine.shutdown` por el protocolo (cliente breve con el token de engine.json) y espera a que el hijo
    /// termine; si no lo hace a tiempo lo mata. true si terminó por sí mismo. Sin hijo lanzado devuelve true.
    /// `save` = false es "Salir sin guardar" (WS-039 c): el motor no guarda la sesión al cerrar.
    /// @thread UI @blocking sí (hasta `wait` más la petición)
    bool shutdown(std::chrono::milliseconds wait = std::chrono::milliseconds(4000), bool save = true);
    /// Espera hasta `wait` a que el hijo termine por sí mismo y, si no, lo mata por su handle (nunca por pid o nombre).
    /// true si terminó solo. Sin hijo vivo devuelve true. @thread UI @blocking sí (hasta `wait` + 1 s)
    bool waitThenKill(std::chrono::milliseconds wait);
    /// Mata el hijo sin avisar (motor colgado antes de relanzar). @thread UI
    void kill();
    /// El motor sigue vivo a propósito (otra ventana lo usa): el destructor no lo mata. Sólo se llama al cerrar la app;
    /// el hilo que lee su salida se abandona (el proceso termina enseguida). @thread UI
    void abandon() noexcept
    {
        abandoned_ = true;
    }

private:
    class Drain;
    std::unique_ptr<juce::ChildProcess> process_;
    std::unique_ptr<Drain> drain_;
    bool launched_ = false;
    bool abandoned_ = false;
};

/// Pide `engine.shutdown` al motor de engine.json y espera la respuesta. Sirve también para un motor que no lanzó la
/// app. `onlyIfLastUi` (WS-198): si queda otra interfaz de escritorio conectada el motor contesta `Kept` y sigue.
/// @thread UI @blocking sí (hasta ~2 s)
ShutdownReply requestEngineShutdown(bool save = true, bool onlyIfLastUi = false);
} // namespace backlinedsp::ui
