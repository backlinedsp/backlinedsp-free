// WS-198 (b): parte común del vigilante y el lanzador del sistema (decisión de valores por defecto, comando del
// relanzamiento, contadores). Lo que habla con cada sistema está en ProcessWatchWin.cpp y ProcessWatchPosix.cpp.
// Ver SystemProcess.h.

#include "engine/SystemProcess.h"

#include <atomic>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__APPLE__)
#include <climits>
#include <cstdlib>
#include <mach-o/dyld.h>
#elif defined(__linux__)
#include <climits>
#include <unistd.h>
#endif

namespace backlinedsp
{
namespace
{
std::atomic<std::uint64_t> gWatchesCreated{0};
std::atomic<std::uint64_t> gProcessesOpened{0};
std::atomic<std::uint64_t> gLaunches{0};
std::atomic<std::uint64_t> gHandoffsTaken{0};

/// Cierra un handle de proceso entregado y no recogido (Windows); en POSIX nunca hay ninguno.
void closeNativeHandle(void* handle) noexcept
{
#if defined(_WIN32)
    if (handle != nullptr)
        CloseHandle(static_cast<HANDLE>(handle));
#else
    (void)handle;
#endif
}

/// Modo con el que el motor decide de verdad (EngineImpl::effectiveUiMode): sólo `--engine` relanza; los demás roles
/// como mucho anotan (Log).
UiRelaunchMode effectiveMode(EngineRole role, UiRelaunchMode mode) noexcept
{
    if (role == EngineRole::Engine)
        return mode;
    return mode == UiRelaunchMode::Log ? UiRelaunchMode::Log : UiRelaunchMode::Off;
}
} // namespace

namespace system_process_detail
{
void countWatchCreated() noexcept
{
    gWatchesCreated.fetch_add(1, std::memory_order_relaxed);
}

void countProcessOpened() noexcept
{
    gProcessesOpened.fetch_add(1, std::memory_order_relaxed);
}

void countLaunch() noexcept
{
    gLaunches.fetch_add(1, std::memory_order_relaxed);
}

void countHandoffTaken() noexcept
{
    gHandoffsTaken.fetch_add(1, std::memory_order_relaxed);
}
} // namespace system_process_detail

LaunchHandoff::~LaunchHandoff()
{
    for (const auto& item : items_)
        closeNativeHandle(item.second);
}

void LaunchHandoff::put(std::int64_t pid, void* handle)
{
    if (handle == nullptr)
        return;
    for (auto& item : items_)
        if (item.first == pid) // no puede pasar (el handle anterior impedía reutilizar el pid); por si acaso
        {
            closeNativeHandle(item.second);
            item.second = handle;
            return;
        }
    if (items_.size() >=
        kMaxPending) // nadie recoge: se cierra el más viejo (el motor siempre recoge en la misma vuelta)
    {
        closeNativeHandle(items_.front().second);
        items_.erase(items_.begin());
    }
    items_.emplace_back(pid, handle);
}

void* LaunchHandoff::take(std::int64_t pid)
{
    for (auto it = items_.begin(); it != items_.end(); ++it)
        if (it->first == pid)
        {
            void* handle = it->second;
            items_.erase(it);
            return handle;
        }
    return nullptr;
}

SystemProcessCounters systemProcessCounters() noexcept
{
    return {gWatchesCreated.load(std::memory_order_relaxed), gProcessesOpened.load(std::memory_order_relaxed),
            gLaunches.load(std::memory_order_relaxed), gHandoffsTaken.load(std::memory_order_relaxed)};
}

UiSupervisionDefaults decideUiSupervisionDefaults(EngineRole role, std::int64_t uiPid, UiRelaunchMode mode) noexcept
{
    UiSupervisionDefaults out;
    if (role != EngineRole::Engine && role != EngineRole::Headless)
        return out; // selftest y scan-worker: nunca
    const auto effective = effectiveMode(role, mode);
    out.watch = uiPid > 0 || effective != UiRelaunchMode::Off;
    out.launcher = role == EngineRole::Engine && effective == UiRelaunchMode::On;
    return out;
}

void applyUiSupervisionDefaults(EngineOptions& options)
{
    const auto wanted = decideUiSupervisionDefaults(options.role, options.uiPid, options.uiRelaunch);
    const bool systemWatch = wanted.watch && !options.processWatchFactory;
    const bool systemLauncher = wanted.launcher && !options.uiLauncherFactory;
    // Sólo si los dos son del sistema: el lanzador entrega al vigilante el handle de lo que lanza (Windows).
    const auto handoff = systemWatch && systemLauncher ? std::make_shared<LaunchHandoff>() : nullptr;
    if (systemWatch)
        options.processWatchFactory = [launcherPid = options.uiPid, handoff]
        { return createSystemProcessWatch(SystemProcessWatchOptions{launcherPid, handoff}); };
    if (systemLauncher)
        options.uiLauncherFactory = [handoff] { return createSystemUiLauncher({}, handoff); };
}

std::filesystem::path currentExecutablePath()
{
#if defined(_WIN32)
    std::wstring path(1024, L'\0');
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0)
            return {};
        if (length < path.size())
        {
            path.resize(length);
            return std::filesystem::path(path);
        }
        path.resize(path.size() * 2); // ruta más larga que el búfer: se repite con el doble
    }
    return {};
#elif defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string path(size, '\0');
    if (_NSGetExecutablePath(path.data(), &size) != 0)
        return {};
    path.resize(std::char_traits<char>::length(path.c_str()));
    char resolved[PATH_MAX];
    if (::realpath(path.c_str(), resolved) != nullptr)
        return std::filesystem::path(resolved);
    return std::filesystem::path(path);
#elif defined(__linux__)
    char buffer[PATH_MAX];
    const auto length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length <= 0)
        return {};
    return std::filesystem::path(std::string(buffer, static_cast<std::size_t>(length)));
#else
    return {};
#endif
}

UiLaunchCommand uiLaunchCommand(const std::filesystem::path& executable)
{
    UiLaunchCommand command;
    command.executable = executable.empty() ? currentExecutablePath() : executable;
    command.workingDirectory = command.executable.parent_path();
    command.takeFocus = kRelaunchedUiTakesFocus;
    command.removedEnvironment = {
        "BACKLINEDSP_ENGINE_TOKEN",
        "WORKSTAGE_ENGINE_TOKEN"}; // también el alias antiguo (WS-230 b) // WS-110: la llave nunca pasa a la interfaz
    return command;
}

#if defined(_WIN32)
std::wstring windowsCommandLine(const UiLaunchCommand& command)
{
    // La ruta entre comillas (puede tener espacios: «Program Files»). Ningún argumento: sin rol = interfaz.
    std::wstring line = L"\"" + command.executable.wstring() + L"\"";
    for (const auto& arg : command.args) // vacío por construcción; si algún día se añade algo, va entre comillas
    {
        const int wide = MultiByteToWideChar(CP_UTF8, 0, arg.data(), static_cast<int>(arg.size()), nullptr, 0);
        std::wstring converted(static_cast<std::size_t>(wide > 0 ? wide : 0), L'\0');
        if (wide > 0)
            MultiByteToWideChar(CP_UTF8, 0, arg.data(), static_cast<int>(arg.size()), converted.data(), wide);
        line += L" \"" + converted + L"\"";
    }
    return line;
}

unsigned short windowsShowCommand(const UiLaunchCommand& command) noexcept
{
    return static_cast<unsigned short>(command.takeFocus ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE);
}
#endif
} // namespace backlinedsp
