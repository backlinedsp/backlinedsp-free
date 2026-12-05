// WS-198 (b): vigilante de procesos y lanzador de la interfaz en macOS y Linux. Ver SystemProcess.h.
//
// ESCRITO SIN COMPILAR NI PROBAR: en la máquina de desarrollo no hay macOS ni toolchain POSIX (sin WSL ni Docker). El
// guion de prueba para un Mac está pendiente (blocked (mac)).
//
// Vigilante (todo desde main, sin esperar nunca):
//  - Hijos propios (la interfaz relanzada): waitpid(pid, WNOHANG) da el código de salida y no deja zombis.
//  - macOS: kqueue con EVFILT_PROC/NOTE_EXIT (EV_ONESHOT) por proceso; kevent() con espera 0 en poll(). ESRCH al
//    registrar = ya terminó. De un proceso que no es hijo nuestro no hay código (exitCode vacío = causa «unknown»).
//  - Linux (best effort): pidfd_open + poll() con espera 0 si el núcleo lo tiene; si no, kill(pid, 0) == ESRCH.
//  - `--ui-pid`: la hora de inicio del proceso (proc_pidinfo en macOS, /proc/<pid>/stat en Linux) no puede ser
//    posterior a la del motor (pid reutilizado).
//  - Zombis: un hijo propio sólo se recoge con waitpid (poll(), o watch() si falla). En Linux watch() no puede fallar
//    sobre un hijo sin recoger (pidfd_open y kill(pid, 0) ven al zombi), así que el relanzado siempre queda vigilado y
//    poll() lo recoge; en macOS kqueue rechaza al zombi con ESRCH y watch() lo recoge en ese momento.
// Lanzador: posix_spawn del propio ejecutable sin argumentos, stdio a /dev/null, nueva sesión (POSIX_SPAWN_SETSID; si
// no existe, grupo nuevo), SIGPIPE por defecto y máscara vacía en el hijo, sin heredar descriptores (macOS:
// POSIX_SPAWN_CLOEXEC_DEFAULT; glibc >= 2.34: addclosefrom_np) y sin BACKLINEDSP_ENGINE_TOKEN en el entorno.
// SIGPIPE: ignoreBrokenPipeSignal() lo ignora en los roles motor (startEngineRunner).

#if !defined(_WIN32)

#include "engine/SystemProcess.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <optional>
#include <spawn.h>
#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <crt_externs.h>
#include <libproc.h>
#include <sys/event.h>
#include <sys/proc_info.h>
#include <sys/time.h>
#elif defined(__linux__)
#include <fstream>
#include <iterator>
#include <poll.h>
#include <sys/syscall.h>
extern char** environ;
#else
extern char** environ;
#endif

namespace backlinedsp
{
namespace
{
char** processEnvironment() noexcept
{
#if defined(__APPLE__)
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

/// Hora de inicio de un proceso, comparable con la de otro proceso de la misma máquina; 0 si no se puede leer.
std::uint64_t processStartKey(pid_t pid)
{
#if defined(__APPLE__)
    struct proc_bsdinfo info{};
    if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, static_cast<int>(sizeof(info))) != static_cast<int>(sizeof(info)))
        return 0;
    return static_cast<std::uint64_t>(info.pbi_start_tvsec) * 1000000u +
           static_cast<std::uint64_t>(info.pbi_start_tvusec);
#elif defined(__linux__)
    std::ifstream in("/proc/" + std::to_string(pid) + "/stat");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto close = text.rfind(')'); // el nombre (campo 2) puede tener espacios y paréntesis
    if (close == std::string::npos || close + 2 >= text.size())
        return 0;
    const char* cursor = text.c_str() + close + 2; // campo 3 (state)
    for (int field = 3; field < 22 && *cursor != '\0'; ++field)
    {
        cursor = std::strchr(cursor, ' ');
        if (cursor == nullptr)
            return 0;
        ++cursor;
    }
    return std::strtoull(cursor, nullptr, 10); // campo 22: starttime (ticks desde el arranque de la máquina)
#else
    (void)pid;
    return 0;
#endif
}

class PosixProcessWatch final : public ProcessWatch
{
public:
    explicit PosixProcessWatch(const SystemProcessWatchOptions& options)
        : launcherPid_(options.launcherPid), selfStart_(processStartKey(::getpid()))
    {
#if defined(__APPLE__)
        kq_ = ::kqueue();
        if (kq_ >= 0)
            ::fcntl(kq_, F_SETFD, FD_CLOEXEC);
#endif
        system_process_detail::countWatchCreated();
    }

    ~PosixProcessWatch() override
    {
        for (auto& entry : entries_)
            if (entry.pidfd >= 0)
                ::close(entry.pidfd);
#if defined(__APPLE__)
        if (kq_ >= 0)
            ::close(kq_);
#endif
    }

    PosixProcessWatch(const PosixProcessWatch&) = delete;
    PosixProcessWatch& operator=(const PosixProcessWatch&) = delete;

    bool watch(std::int64_t pid) override
    {
        if (pid <= 0 || pid > INT_MAX)
            return false;
        if (std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.pid == pid; }))
            return true;
        const auto native = static_cast<pid_t>(pid);
        if (pid == launcherPid_)
        {
            const auto start = processStartKey(native);
            if (start == 0 || selfStart_ == 0 || start > selfStart_)
                return false; // otro proceso con el pid de la interfaz que lanzó el motor (no es hijo nuestro)
        }
        Entry entry;
        entry.pid = pid;
#if defined(__APPLE__)
        if (kq_ < 0)
            return false;
        struct kevent change{};
        EV_SET(&change, static_cast<uintptr_t>(native), EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
        if (::kevent(kq_, &change, 1, nullptr, 0, nullptr) == -1)
        {
            reapIfChild(native); // ESRCH: ya terminó; si era hijo nuestro, que no quede zombi
            return false;
        }
#elif defined(__linux__)
#if defined(SYS_pidfd_open)
        entry.pidfd = static_cast<int>(::syscall(SYS_pidfd_open, native, 0));
        if (entry.pidfd >= 0)
            ::fcntl(entry.pidfd, F_SETFD, FD_CLOEXEC);
        else if (errno == ESRCH)
        {
            reapIfChild(native); // no existe; un hijo nuestro sin recoger sí existiría (zombi), pero por si acaso
            return false;
        }
#endif
        if (entry.pidfd < 0 && ::kill(native, 0) != 0 && errno == ESRCH)
        {
            reapIfChild(native);
            return false;
        }
#else
        return false; // sistema sin vigilante
#endif
        system_process_detail::countProcessOpened();
        entries_.push_back(entry);
        return true;
    }

    std::vector<ProcessExit> poll() override
    {
        std::vector<ProcessExit> exited;
#if defined(__APPLE__)
        if (kq_ >= 0)
        {
            struct kevent events[8];
            const timespec zero{0, 0};
            for (;;)
            {
                const int count = ::kevent(kq_, nullptr, 0, events, 8, &zero);
                if (count <= 0)
                    break;
                for (int i = 0; i < count; ++i)
                    if (events[i].filter == EVFILT_PROC && (events[i].fflags & NOTE_EXIT) != 0)
                        for (auto& entry : entries_)
                            if (entry.pid == static_cast<std::int64_t>(events[i].ident))
                                entry.exitSeen = true;
                if (count < 8)
                    break;
            }
        }
#endif
        for (auto it = entries_.begin(); it != entries_.end();)
        {
            const auto native = static_cast<pid_t>(it->pid);
            // Hijo propio (la interfaz relanzada): waitpid lo recoge y da su código.
            int status = 0;
            const pid_t reaped = ::waitpid(native, &status, WNOHANG);
            if (reaped == native)
            {
                ProcessExit exit;
                exit.pid = it->pid;
                if (WIFEXITED(status))
                    exit.exitCode = static_cast<std::uint32_t>(WEXITSTATUS(status));
                exited.push_back(exit); // muerto por una señal: sin código (causa «unknown»)
                it = erase(it);
                continue;
            }
            const bool child = reaped == 0; // 0 = hijo nuestro y vivo; -1 (ECHILD) = no es hijo nuestro
#if defined(__linux__)
            if (!it->exitSeen && !child)
            {
                if (it->pidfd >= 0)
                {
                    struct pollfd probe{it->pidfd, POLLIN, 0};
                    it->exitSeen = ::poll(&probe, 1, 0) > 0;
                }
                else
                    it->exitSeen = ::kill(native, 0) != 0 && errno == ESRCH;
            }
#endif
            if (!it->exitSeen || (child && ++it->reapPolls < 4))
            {
                ++it; // vivo, o hijo que aún no se puede recoger (se reintenta hasta ~1 s)
                continue;
            }
            ProcessExit exit;
            exit.pid = it->pid;
            exited.push_back(exit);
            it = erase(it);
        }
        return exited;
    }

private:
    struct Entry
    {
        std::int64_t pid = 0;
        int pidfd = -1;        ///< Linux con pidfd_open; -1 = sondeo con kill(pid, 0)
        bool exitSeen = false; ///< el sistema dijo que terminó (kqueue o pidfd)
        int reapPolls = 0;
    };

    std::vector<Entry>::iterator erase(std::vector<Entry>::iterator it)
    {
        if (it->pidfd >= 0)
            ::close(it->pidfd);
        return entries_.erase(it);
    }

    static void reapIfChild(pid_t pid) noexcept
    {
        int status = 0;
        (void)::waitpid(pid, &status, WNOHANG);
    }

    std::int64_t launcherPid_ = 0;
    std::uint64_t selfStart_ = 0;
    std::vector<Entry> entries_;
#if defined(__APPLE__)
    int kq_ = -1;
#endif
};

class PosixUiLauncher final : public UiLauncher
{
public:
    explicit PosixUiLauncher(std::filesystem::path executable) : executable_(std::move(executable))
    {
    }

    std::optional<std::int64_t> launch() override
    {
        const auto command = uiLaunchCommand(executable_);
        if (command.executable.empty())
            return std::nullopt;
        const std::string path = command.executable.string();

        std::vector<std::string> args{path};
        args.insert(args.end(), command.args.begin(), command.args.end()); // vacío: sin rol = interfaz
        std::vector<char*> argv;
        for (auto& arg : args)
            argv.push_back(arg.data());
        argv.push_back(nullptr);

        std::vector<std::string> kept;
        for (char** entry = processEnvironment(); entry != nullptr && *entry != nullptr; ++entry)
        {
            const std::string text(*entry);
            const bool drop = std::any_of(command.removedEnvironment.begin(), command.removedEnvironment.end(),
                                          [&](const std::string& name) { return text.rfind(name + "=", 0) == 0; });
            if (!drop)
                kept.push_back(text);
        }
        std::vector<char*> envp;
        for (auto& entry : kept)
            envp.push_back(entry.data());
        envp.push_back(nullptr);

        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
#if defined(__linux__) && defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 34))
        posix_spawn_file_actions_addclosefrom_np(&actions, 3);
#endif

        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        short flags = POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK;
#if defined(POSIX_SPAWN_SETSID)
        flags |= POSIX_SPAWN_SETSID;
#else
        flags |= POSIX_SPAWN_SETPGROUP;
        posix_spawnattr_setpgroup(&attributes, 0);
#endif
#if defined(__APPLE__)
        flags |= POSIX_SPAWN_CLOEXEC_DEFAULT; // sólo hereda 0, 1 y 2 (los /dev/null de arriba)
#endif
        posix_spawnattr_setflags(&attributes, flags);
        sigset_t defaults;
        sigemptyset(&defaults);
        sigaddset(&defaults, SIGPIPE); // el motor lo ignora; la interfaz vuelve a tenerlo por defecto
        posix_spawnattr_setsigdefault(&attributes, &defaults);
        sigset_t mask;
        sigemptyset(&mask);
        posix_spawnattr_setsigmask(&attributes, &mask);

        pid_t pid = 0;
        const int result = ::posix_spawn(&pid, path.c_str(), &actions, &attributes, argv.data(), envp.data());
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&actions);
        if (result != 0)
            return std::nullopt;
        system_process_detail::countLaunch();
        return static_cast<std::int64_t>(pid);
    }

private:
    std::filesystem::path executable_;
};
} // namespace

std::unique_ptr<ProcessWatch> createSystemProcessWatch(const SystemProcessWatchOptions& options)
{
    return std::make_unique<PosixProcessWatch>(options);
}

std::unique_ptr<UiLauncher> createSystemUiLauncher(const std::filesystem::path& executable,
                                                   std::shared_ptr<LaunchHandoff> handoff)
{
    // POSIX no usa la entrega: el relanzado es hijo del motor y su pid no se reutiliza hasta que waitpid lo recoge,
    // cosa que sólo hace poll() (o watch() si falla). Un hijo que nadie vigilara quedaría zombi hasta que el motor
    // saliera; EngineImpl siempre llama a watch() con el pid recién lanzado en la misma vuelta.
    (void)handoff;
    return std::make_unique<PosixUiLauncher>(executable);
}

void ignoreBrokenPipeSignal() noexcept
{
    struct sigaction action{};
    action.sa_handler = SIG_IGN;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    ::sigaction(SIGPIPE, &action, nullptr);
}
} // namespace backlinedsp

#endif // !_WIN32
