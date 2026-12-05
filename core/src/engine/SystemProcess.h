#pragma once

// WS-198 (b): el vigilante de procesos y el lanzador de la interfaz DEL SISTEMA, y cuándo los pone createEngine() por
// defecto. Las costuras (ProcessWatch, UiLauncher) y la política (UiSupervisor) son de la parte a; aquí sólo vive lo
// que habla con el sistema operativo. No es API pública: vive en core/src.
//
// Windows (ProcessWatchWin.cpp, probado): handle SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION por proceso vigilado,
// WaitForSingleObject(h, 0) + GetExitCodeProcess en poll(); el lanzador usa CreateProcessW sin heredar handles, sin
// consola, con un entorno sin BACKLINEDSP_ENGINE_TOKEN y STARTF_USESHOWWINDOW + SW_SHOWNOACTIVATE, y entrega el handle
// del proceso creado al vigilante (LaunchHandoff). POSIX (ProcessWatchPosix.cpp, escrito y SIN COMPILAR NI PROBAR en
// esta máquina): kqueue EVFILT_PROC/NOTE_EXIT en macOS, pidfd_open o kill(pid, 0) en Linux, waitpid(WNOHANG) para los
// hijos propios (la interfaz relanzada); el lanzador usa posix_spawn con stdio a /dev/null, nueva sesión y SIGPIPE por
// defecto en el hijo.
//
// Nada de esto corre en el hilo de audio: el motor llama a watch()/poll()/launch() desde main (Engine::pump()).

#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/engine/UiSupervision.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace backlinedsp
{
// --- Decisiones de diseño (WS-198; sin respuesta se aplica la recomendada) -------------------------------

/// D2 · La ventana relanzada. false = (a) recomendada: aparece sin quitar el foco (SW_SHOWNOACTIVATE; en la barra de
/// tareas). true = (b) se pide mostrarla activa (SW_SHOWNORMAL). Ojo: en Windows un proceso en segundo plano (el motor)
/// no puede dar el primer plano a su hijo; con (b) la ventana seguiría casi siempre sin foco salvo que la interfaz lo
/// fuerce.
/// @thread any @owner constante @blocking no
inline constexpr bool kRelaunchedUiTakesFocus = false;

// D1 (A, recomendada: el motor nunca se apaga solo) no tiene constante: ningún camino de este módulo ni de UiSupervisor
// apaga el motor. Una opción B se enchufaría en EngineImpl::pumpUiSupervision() tras `gaveUp`.
// D3 (adopción con aviso) y D4 (sin icono en la bandeja) son de la interfaz (partes c1 y c2): nada aquí.

// --- Entrega lanzador -> vigilante ---------------------------------------------------------------------------------

/// Handles de procesos recién lanzados que el lanzador entrega al vigilante (Windows). Entre CreateProcessW y watch()
/// el proceso nunca queda sin un handle abierto, así que el sistema no puede reutilizar su pid en medio. En POSIX no
/// hace falta: el relanzado es hijo del motor y su pid no se reutiliza hasta que waitpid lo recoge (lo hace poll()). Lo
/// que nadie recoge se cierra al destruirse (y nunca hay más de kMaxPending). @thread main @owner compartido entre el
/// lanzador y el vigilante (shared_ptr) @blocking no
class LaunchHandoff
{
public:
    static constexpr std::size_t kMaxPending = 8;

    LaunchHandoff() = default;
    ~LaunchHandoff();
    LaunchHandoff(const LaunchHandoff&) = delete;
    LaunchHandoff& operator=(const LaunchHandoff&) = delete;

    /// El lanzador deja el handle (Windows: HANDLE) de `pid`; pasa a ser del entregador. @thread main
    void put(std::int64_t pid, void* handle);

    /// El vigilante se queda con el handle de `pid` (nullptr si no hay). @thread main
    [[nodiscard]] void* take(std::int64_t pid);

    /// Handles entregados y aún sin recoger. @thread main
    [[nodiscard]] std::size_t pending() const noexcept
    {
        return items_.size();
    }

private:
    std::vector<std::pair<std::int64_t, void*>> items_;
};

// --- Vigilante ------------------------------------------------------------------------------------------------------

/// @thread main @owner valor @blocking no
struct SystemProcessWatchOptions
{
    /// Pid de `--ui-pid`: la interfaz que lanzó este motor nació ANTES que él. Si el proceso que hoy tiene ese pid
    /// nació después que el motor, es otro (el sistema reutilizó el pid tras morir la interfaz) y watch() lo rechaza.
    /// 0 = no hay.
    std::int64_t launcherPid = 0;
    /// Handles que entrega el lanzador del sistema (Windows); nullptr = abrir cada proceso por su pid.
    std::shared_ptr<LaunchHandoff> handoff;
};

/// Vigilante de procesos del sistema. Windows: completo. macOS y Linux: escrito, sin probar. Otros: watch() siempre
/// false. @thread main @owner el llamante @blocking no
std::unique_ptr<ProcessWatch> createSystemProcessWatch(const SystemProcessWatchOptions& options = {});

// --- Lanzador -------------------------------------------------------------------------------------------------------

/// Lo que el lanzador del sistema ejecuta. Se construye aparte para poder comprobarlo sin lanzar nada (la interfaz real
/// no se ejecuta en ninguna prueba). @thread any @owner valor @blocking no
struct UiLaunchCommand
{
    std::filesystem::path executable; ///< el propio ejecutable del motor, o el inyectado (pruebas: el señuelo)
    std::vector<std::string> args;    ///< siempre vacío: sin rol, el ejecutable arranca como interfaz y adopta el motor
    std::filesystem::path workingDirectory; ///< la carpeta del ejecutable
    bool takeFocus = kRelaunchedUiTakesFocus;
    std::vector<std::string> removedEnvironment; ///< variables que el hijo no hereda (la llave de WS-110)
};

/// Comando del relanzamiento. `executable` vacío = el propio ejecutable de este proceso. @thread any @owner valor
/// @blocking no
UiLaunchCommand uiLaunchCommand(const std::filesystem::path& executable = {});

#if defined(_WIN32)
/// Línea de órdenes de CreateProcessW para `command`: la ruta entre comillas y nada más. @thread any @owner valor
/// @blocking no
std::wstring windowsCommandLine(const UiLaunchCommand& command);

/// `SW_SHOWNOACTIVATE` (D2 a) o `SW_SHOWNORMAL` (D2 b). @thread any @owner valor @blocking no
unsigned short windowsShowCommand(const UiLaunchCommand& command) noexcept;
#endif

/// Lanzador del sistema: ejecuta uiLaunchCommand(executable) desacoplado (sin heredar handles ni tuberías, sin consola,
/// sin la llave de WS-110) y devuelve el pid. `executable` vacío = el propio ejecutable (sólo lo usa el motor real; las
/// pruebas pasan siempre el señuelo). Con `handoff` (Windows), el handle del proceso creado se entrega al vigilante en
/// lugar de cerrarse. @thread main @owner el llamante @blocking no
std::unique_ptr<UiLauncher> createSystemUiLauncher(const std::filesystem::path& executable = {},
                                                   std::shared_ptr<LaunchHandoff> handoff = {});

/// Ruta del ejecutable de este proceso (vacía si el sistema no la da). @thread any @owner valor @blocking no
std::filesystem::path currentExecutablePath();

// --- Valores por defecto de createEngine() --------------------------------------------------------------------------

/// @thread any @owner valor @blocking no
struct UiSupervisionDefaults
{
    bool watch = false;    ///< poner el vigilante del sistema
    bool launcher = false; ///< poner el lanzador del sistema (el propio ejecutable)
};

/// Qué pone createEngine() si las fábricas de EngineOptions están vacías. Vigilante: sólo en los roles motor
/// (`--engine`, `--headless`) y si hay algo que vigilar (`--ui-pid`) o el modo efectivo no es Off (`--headless` sólo
/// admite Log). Lanzador: sólo `--engine` con modo On. `--headless` sin `--ui-pid` (ni `log`) no crea nada.
/// @thread any @owner valor @blocking no
UiSupervisionDefaults decideUiSupervisionDefaults(EngineRole role, std::int64_t uiPid, UiRelaunchMode mode) noexcept;

/// Rellena las fábricas vacías de `options` según decideUiSupervisionDefaults(); las inyectadas no se tocan. Si pone
/// las dos, comparten un LaunchHandoff. @thread main @owner modifica `options` @blocking no
void applyUiSupervisionDefaults(EngineOptions& options);

// --- POSIX ----------------------------------------------------------------------------------------------------------

/// Roles motor (`--engine`, `--headless`: la llama startEngineRunner(), que sólo se usa en esos roles; el proceso de la
/// interfaz nunca la llama): ignorar SIGPIPE para no morir al escribir en la tubería de una interfaz muerta (su stdout
/// y su stderr) ni en un socket cerrado. No hace nada en Windows (allí la escritura falla sin más).
/// @thread main (al arrancar) @owner el proceso @blocking no
void ignoreBrokenPipeSignal() noexcept;

// --- Contadores (diagnóstico y pruebas) -----------------------------------------------------------------------------

/// Lo que este proceso ha hecho con procesos ajenos desde que arrancó. @thread any @owner valor @blocking no
struct SystemProcessCounters
{
    std::uint64_t watchesCreated = 0;  ///< vigilantes del sistema creados
    std::uint64_t processesOpened = 0; ///< procesos vigilados (handle, registro kqueue/pidfd o handle entregado)
    std::uint64_t launches = 0;        ///< procesos creados por el lanzador del sistema
    std::uint64_t handoffsTaken = 0;   ///< procesos vigilados con el handle que entregó el lanzador (sin OpenProcess)
};

/// @thread any @owner valor @blocking no
SystemProcessCounters systemProcessCounters() noexcept;

namespace system_process_detail
{
/// Sólo para ProcessWatchWin.cpp y ProcessWatchPosix.cpp. @thread any @blocking no
void countWatchCreated() noexcept;
void countProcessOpened() noexcept;
void countLaunch() noexcept;
void countHandoffTaken() noexcept;
} // namespace system_process_detail
} // namespace backlinedsp
