// WS-198 (b): vigilante de procesos y lanzador de la interfaz en Windows. Ver SystemProcess.h.
//
// Vigilante: un handle SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION por proceso (basta con el mismo usuario; no pide
// permisos de escritura ni de terminar). Mientras el handle está abierto el sistema no reutiliza el pid, así que el
// número sigue siendo de ese proceso hasta que poll() informa de su salida y lo cierra. poll() = WaitForSingleObject(h,
// 0) por proceso: no espera nunca (≈ 1 µs por handle). Todo desde main; nada en el hilo de audio. Lanzador:
// CreateProcessW con bInheritHandles = FALSE (ni sockets, ni engine.lock, ni la tubería de la interfaz muerta),
// DETACHED_PROCESS (un programa de consola, como el señuelo de las pruebas, no abre ninguna consola; la app es GUI y no
// le afecta), CREATE_NEW_PROCESS_GROUP, un entorno sin BACKLINEDSP_ENGINE_TOKEN y STARTF_USESHOWWINDOW +
// SW_SHOWNOACTIVATE (D2). Con un LaunchHandoff compartido, el lanzador no cierra el handle del proceso que crea: se lo
// entrega al vigilante, que lo usa en lugar de abrir el pid (sin hueco en el que el sistema pudiera reutilizarlo).

#if defined(_WIN32)

#include "engine/SystemProcess.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cwctype>

namespace backlinedsp
{
namespace
{
std::uint64_t fileTimeTicks(const FILETIME& t) noexcept
{
    return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}

/// Hora de creación de un proceso (unidades de 100 ns); 0 si no se puede leer.
std::uint64_t creationTicks(HANDLE process) noexcept
{
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(process, &creation, &exit, &kernel, &user))
        return 0;
    return fileTimeTicks(creation);
}

class WindowsProcessWatch final : public ProcessWatch
{
public:
    explicit WindowsProcessWatch(const SystemProcessWatchOptions& options)
        : launcherPid_(options.launcherPid), selfCreation_(creationTicks(GetCurrentProcess())),
          handoff_(options.handoff)
    {
        system_process_detail::countWatchCreated();
    }

    ~WindowsProcessWatch() override
    {
        for (auto& entry : entries_)
            CloseHandle(entry.handle);
    }

    WindowsProcessWatch(const WindowsProcessWatch&) = delete;
    WindowsProcessWatch& operator=(const WindowsProcessWatch&) = delete;

    bool watch(std::int64_t pid) override
    {
        if (pid <= 0 || pid > 0xFFFFFFFFLL)
            return false;
        // Ya vigilado: el handle abierto impide que el pid sea de otro proceso; no se abre un segundo handle.
        if (std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.pid == pid; }))
            return true;
        // Relanzado por el lanzador del sistema: su handle lo abrió CreateProcessW y nunca se cerró.
        if (handoff_)
            if (void* given = handoff_->take(pid))
            {
                HANDLE handle = static_cast<HANDLE>(given);
                if (WaitForSingleObject(handle, 0) == WAIT_OBJECT_0)
                {
                    CloseHandle(handle); // ya terminó: como con cualquier otro pid, no hay nada que vigilar
                    return false;
                }
                system_process_detail::countHandoffTaken();
                system_process_detail::countProcessOpened();
                entries_.push_back({pid, handle});
                return true;
            }
        HANDLE handle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
        if (handle == nullptr)
            return false; // no existe (o no es de este usuario)
        if (pid == launcherPid_)
        {
            // `--ui-pid`: la interfaz que lanzó el motor nació antes que él. Un proceso más nuevo con ese pid es otro.
            const auto created = creationTicks(handle);
            if (created == 0 || selfCreation_ == 0 || created > selfCreation_)
            {
                CloseHandle(handle);
                return false;
            }
        }
        if (WaitForSingleObject(handle, 0) == WAIT_OBJECT_0)
        {
            CloseHandle(handle); // ya terminó: no hay nada que vigilar
            return false;
        }
        system_process_detail::countProcessOpened();
        entries_.push_back({pid, handle});
        return true;
    }

    std::vector<ProcessExit> poll() override
    {
        std::vector<ProcessExit> exited; // sin reserva: vacío no asigna (lo normal en cada vuelta)
        for (auto it = entries_.begin(); it != entries_.end();)
        {
            if (WaitForSingleObject(it->handle, 0) != WAIT_OBJECT_0)
            {
                ++it; // sigue vivo (WAIT_FAILED no cuenta como salida: nunca se relanza por un error de consulta)
                continue;
            }
            ProcessExit exit;
            exit.pid = it->pid;
            DWORD code = 0;
            if (GetExitCodeProcess(it->handle, &code))
                exit.exitCode = static_cast<std::uint32_t>(code);
            CloseHandle(it->handle);
            it = entries_.erase(it);
            exited.push_back(exit);
        }
        return exited;
    }

private:
    struct Entry
    {
        std::int64_t pid = 0;
        HANDLE handle = nullptr;
    };

    std::int64_t launcherPid_ = 0;
    std::uint64_t selfCreation_ = 0;
    std::shared_ptr<LaunchHandoff> handoff_;
    std::vector<Entry> entries_;
};

/// Bloque de entorno UTF-16 de este proceso sin las variables de `removed` (nombres sin distinguir mayúsculas).
std::vector<wchar_t> environmentWithout(const std::vector<std::string>& removed)
{
    std::vector<std::wstring> names;
    for (const auto& name : removed)
    {
        std::wstring wide(name.begin(), name.end()); // nombres ASCII
        std::transform(wide.begin(), wide.end(), wide.begin(), [](wchar_t c) { return std::towupper(c); });
        names.push_back(wide + L"=");
    }
    std::vector<wchar_t> block;
    if (wchar_t* strings = GetEnvironmentStringsW())
    {
        for (const wchar_t* entry = strings; *entry != L'\0'; entry += wcslen(entry) + 1)
        {
            std::wstring upper(entry);
            std::transform(upper.begin(), upper.end(), upper.begin(), [](wchar_t c) { return std::towupper(c); });
            const bool drop = std::any_of(names.begin(), names.end(),
                                          [&](const std::wstring& prefix) { return upper.rfind(prefix, 0) == 0; });
            if (!drop)
                block.insert(block.end(), entry, entry + wcslen(entry) + 1);
        }
        FreeEnvironmentStringsW(strings);
    }
    if (block.empty())
        block.push_back(L'\0'); // bloque vacío = dos ceros
    block.push_back(L'\0');
    return block;
}

class WindowsUiLauncher final : public UiLauncher
{
public:
    WindowsUiLauncher(std::filesystem::path executable, std::shared_ptr<LaunchHandoff> handoff)
        : executable_(std::move(executable)), handoff_(std::move(handoff))
    {
    }

    std::optional<std::int64_t> launch() override
    {
        const auto command = uiLaunchCommand(executable_);
        if (command.executable.empty())
            return std::nullopt;
        auto commandLine = windowsCommandLine(command);
        auto environment = environmentWithout(command.removedEnvironment);

        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW; // sin STARTF_USESTDHANDLES: nada de la tubería del motor
        startup.wShowWindow = windowsShowCommand(command);
        PROCESS_INFORMATION info{};
        const DWORD flags = DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT;
        const auto directory = command.workingDirectory.wstring();
        if (!CreateProcessW(command.executable.c_str(), commandLine.data(), nullptr, nullptr,
                            FALSE /* bInheritHandles */, flags, environment.data(),
                            directory.empty() ? nullptr : directory.c_str(), &startup, &info))
            return std::nullopt;
        CloseHandle(info.hThread);
        if (handoff_)
            handoff_->put(static_cast<std::int64_t>(info.dwProcessId), info.hProcess); // lo recoge watch(pid)
        else
            CloseHandle(info.hProcess); // el vigilante abrirá el pid (watch(pid) justo después, en la misma vuelta)
        system_process_detail::countLaunch();
        return static_cast<std::int64_t>(info.dwProcessId);
    }

private:
    std::filesystem::path executable_;
    std::shared_ptr<LaunchHandoff> handoff_;
};
} // namespace

std::unique_ptr<ProcessWatch> createSystemProcessWatch(const SystemProcessWatchOptions& options)
{
    return std::make_unique<WindowsProcessWatch>(options);
}

std::unique_ptr<UiLauncher> createSystemUiLauncher(const std::filesystem::path& executable,
                                                   std::shared_ptr<LaunchHandoff> handoff)
{
    return std::make_unique<WindowsUiLauncher>(executable, std::move(handoff));
}

void ignoreBrokenPipeSignal() noexcept
{
    // Windows no tiene SIGPIPE: escribir en una tubería sin lector devuelve un error y el motor sigue.
}
} // namespace backlinedsp

#endif // _WIN32
