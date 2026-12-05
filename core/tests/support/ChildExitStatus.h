#pragma once

// WS-240: cómo terminó un proceso hijo en POSIX (código de salida o señal). `juce::ChildProcess` no sirve para esto
// fuera de Windows: si el hijo muere por una señal (SIGABRT, SIGSEGV), `isRunning()` lo recoge con waitpid sin guardar
// nada y `getExitCode()` devuelve 0, así que un hijo que se cae parece uno que terminó bien. Este lanzador usa
// posix_spawn + waitpid y conserva las dos cosas. Sólo para tests; en Windows los tests siguen con juce::ChildProcess
// (allí el código de salida de una caída es el de la excepción, p. ej. 0xC0000005).

#if !defined(_WIN32)
#include <cerrno>
#include <chrono>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace backlinedsp::test
{
struct ChildExit
{
    bool finished = false; ///< terminó dentro del plazo (si no, se mató con SIGKILL)
    bool exited = false;   ///< terminó con exit()/return de main (WIFEXITED)
    int exitCode = 0;      ///< WEXITSTATUS si exited
    bool signaled = false; ///< lo terminó una señal (WIFSIGNALED)
    int signal = 0;        ///< WTERMSIG si signaled

    /// «Código distinto de 0» en el sentido de Windows: salió con código != 0 o lo mató una señal.
    bool failed() const noexcept
    {
        return signaled || (exited && exitCode != 0);
    }

    std::string describe() const
    {
        if (!finished)
            return "sin terminar en el plazo (se mato con SIGKILL)";
        if (signaled)
            return "senal " + std::to_string(signal);
        return "codigo de salida " + std::to_string(exitCode);
    }
};

/// Lanza `args` (args[0] = ruta del ejecutable) con el entorno actual, stdout y stderr a /dev/null, y espera hasta
/// `timeout`; si vence, lo mata con SIGKILL y lo recoge (nunca deja zombis). nullopt si no se pudo lanzar.
/// @thread cualquiera @blocking sí (hasta `timeout`)
inline std::optional<ChildExit> runChild(const std::vector<std::string>& args, std::chrono::milliseconds timeout)
{
    if (args.empty())
        return std::nullopt;
    std::vector<char*> argv;
    for (const auto& arg : args)
        argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int spawned = ::posix_spawn(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (spawned != 0)
        return std::nullopt;

    ChildExit result;
    int status = 0;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;)
    {
        const pid_t reaped = ::waitpid(pid, &status, WNOHANG);
        if (reaped == pid)
        {
            result.finished = true;
            break;
        }
        if (reaped < 0 && errno != EINTR)
            return std::nullopt;
        if (std::chrono::steady_clock::now() >= deadline)
        {
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR)
            {
            }
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    result.exited = WIFEXITED(status);
    result.exitCode = result.exited ? WEXITSTATUS(status) : 0;
    result.signaled = WIFSIGNALED(status);
    result.signal = result.signaled ? WTERMSIG(status) : 0;
    return result;
}
} // namespace backlinedsp::test
#endif
