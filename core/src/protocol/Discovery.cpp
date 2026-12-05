// Descubrimiento del motor (ADR-0003 §c.1): carpeta de datos, engine.json y engine.lock (WS-017).

#include "backlinedsp/protocol/ProtocolServer.h"

#include "protocol/Env.h"
#include "session/AtomicFile.h"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;
namespace fs = std::filesystem;

std::string envValue(const char* name)
{
    return getEnv(name);
}

fs::path lockFilePath()
{
    return userDataDirectory() / "engine.lock";
}

fs::path discoveryFilePath()
{
    return userDataDirectory() / "engine.json";
}

#if defined(_WIN32)
class WindowsLock final : public EngineInstanceLock
{
public:
    WindowsLock(fs::path file, HANDLE handle) : file_(std::move(file)), handle_(handle)
    {
    }
    ~WindowsLock() override
    {
        // Cerrar el handle libera el bloqueo; el SO lo hace también si el proceso muere.
        CloseHandle(handle_);
    }
    const fs::path& file() const noexcept override
    {
        return file_;
    }

private:
    fs::path file_;
    HANDLE handle_;
};
#else
class PosixLock final : public EngineInstanceLock
{
public:
    PosixLock(fs::path file, int fd) : file_(std::move(file)), fd_(fd)
    {
    }
    ~PosixLock() override
    {
        ::close(fd_); // libera el flock
    }
    const fs::path& file() const noexcept override
    {
        return file_;
    }

private:
    fs::path file_;
    int fd_;
};
#endif
} // namespace

DataDirectories defaultDataDirectories()
{
#if defined(_WIN32)
    const auto local = envValue("LOCALAPPDATA");
    const fs::path base = local.empty() ? fs::temp_directory_path() : fs::path(local);
#elif defined(__APPLE__)
    const fs::path base = fs::path(envValue("HOME")) / "Library" / "Application Support";
#else
    const auto xdg = envValue("XDG_DATA_HOME");
    const fs::path base = xdg.empty() ? fs::path(envValue("HOME")) / ".local" / "share" : fs::path(xdg);
#endif
    return {base / "BacklineDSP", base / "Workstage"};
}

fs::path userDataDirectory()
{
    // BACKLINEDSP_DATA_DIR (o su alias WORKSTAGE_DATA_DIR) sustituye a la carpeta de datos: lo usan los tests y
    // `--headless --selftest` para no pisar el engine.json de un motor real. WS-230 (b): es la ÚNICA función que
    // decide la carpeta (la interfaz la llama; antes tenía una copia propia).
    if (auto overridePath = getAppEnvPath(kDataDirEnvVar); !overridePath.empty()) // WS-278: sin pérdida en Windows
        return overridePath;
    return defaultDataDirectories().current;
}

bool writeDiscoveryFile(const EngineDiscoveryInfo& info)
{
    std::error_code ec;
    fs::create_directories(userDataDirectory(), ec);
    if (ec)
        return false;
    json document{{"pid", info.pid},
                  {"port", info.port},
                  {"httpPort", info.httpPort},
                  {"token", info.token},
                  {"protocolVersion", std::to_string(info.protocolVersion.majorVersion) + "." +
                                          std::to_string(info.protocolVersion.minorVersion)},
                  {"instanceId", info.instanceId}};
    if (info.role) // WS-198
        document["role"] = *info.role;
    const auto file = discoveryFilePath();
    const auto result = session_detail::writeFileAtomic(file, document.dump(2) + "\n", false);
    if (!result.ok)
        return false;
#if !defined(_WIN32)
    // Sólo el usuario. En Windows %LOCALAPPDATA% ya hereda una ACL de usuario.
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
#endif
    return true;
}

std::optional<EngineDiscoveryInfo> readDiscoveryFile()
{
    std::ifstream stream(discoveryFilePath(), std::ios::binary);
    if (!stream)
        return std::nullopt;
    std::stringstream buffer;
    buffer << stream.rdbuf();
    const auto document = json::parse(buffer.str(), nullptr, false);
    if (document.is_discarded() || !document.is_object())
        return std::nullopt;
    try
    {
        EngineDiscoveryInfo info;
        info.pid = document.at("pid").get<std::int64_t>();
        const auto readPort = [](const json& value) -> std::optional<std::uint16_t>
        {
            if (!value.is_number_integer())
                return std::nullopt;
            const auto number = value.get<std::int64_t>();
            if (number < 1 || number > 65535)
                return std::nullopt;
            return static_cast<std::uint16_t>(number);
        };
        const auto port = readPort(document.at("port"));
        if (!port)
            return std::nullopt;
        info.port = *port;
        info.httpPort = info.port;
        if (document.contains("httpPort"))
        {
            const auto httpPort = readPort(document.at("httpPort"));
            if (!httpPort)
                return std::nullopt;
            info.httpPort = *httpPort;
        }
        info.token = document.at("token").get<std::string>();
        info.instanceId = document.value("instanceId", std::string{});
        if (document.contains("role") && document.at("role").is_string()) // WS-198: ausente en motores anteriores
            info.role = document.at("role").get<std::string>();
        const auto version = document.value("protocolVersion", std::string("1.0"));
        const auto dot = version.find('.');
        if (dot != std::string::npos)
            info.protocolVersion =
                ProtocolVersion{std::stoi(version.substr(0, dot)), std::stoi(version.substr(dot + 1))};
        return info;
    }
    catch (const std::exception&)
    {
        return std::nullopt;
    }
}

namespace
{
/// Toma el bloqueo exclusivo de `file` (que debe poder crearse); nullptr si otro proceso lo tiene.
std::unique_ptr<EngineInstanceLock> acquireLockFile(const fs::path& file)
{
#if defined(_WIN32)
    // Sin FILE_SHARE_*: un segundo CreateFile del mismo archivo falla mientras el primero siga abierto.
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return nullptr;
    OVERLAPPED overlapped{};
    if (!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &overlapped))
    {
        CloseHandle(handle);
        return nullptr;
    }
    return std::make_unique<WindowsLock>(file, handle);
#else
    const int fd = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
        return nullptr;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0)
    {
        ::close(fd);
        return nullptr;
    }
    return std::make_unique<PosixLock>(file, fd);
#endif
}
} // namespace

std::unique_ptr<EngineInstanceLock> tryAcquireEngineLock()
{
    std::error_code ec;
    fs::create_directories(userDataDirectory(), ec);
    return acquireLockFile(lockFilePath());
}

bool isEngineLockHeldAt(const fs::path& lockFile)
{
    // Sin archivo no hay motor: no se crea (la carpeta puede ser la antigua de Workstage, que no se toca).
    std::error_code ec;
    if (!fs::exists(lockFile, ec))
        return false;
    return acquireLockFile(lockFile) == nullptr;
}

bool isEngineLockHeld()
{
    // Si se puede tomar, nadie lo tiene; al soltarlo vuelve a quedar libre.
    return tryAcquireEngineLock() == nullptr;
}
} // namespace backlinedsp
