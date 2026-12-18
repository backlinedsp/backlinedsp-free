#include "session/AtomicFile.h"

#include "protocol/EngineTexts.h"
#include "session/RenameRetry.h"

#include <ctime>
#include <fstream>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace backlinedsp::session_detail
{
namespace
{
/// Un fallo con su motivo: el texto en español sale de la misma fila que el catálogo (`engine.cause.io.*`), así que el
/// `error` de siempre y la causa con forma no pueden separarse. `detail` = el texto del sistema, si lo hay.
AtomicWriteResult failure(std::string_view code, std::string_view detail = {})
{
    const auto cause = engine_texts::causeIo(code, detail, "");
    return {false, engine_texts::causeMessage(cause), std::string(code), std::string(detail)};
}
} // namespace

fs::path tempPathFor(const fs::path& file)
{
    auto tmp = file;
    tmp += ".tmp";
    return tmp;
}

fs::path backupPathFor(const fs::path& file)
{
    auto bak = file;
    bak += ".bak";
    return bak;
}

bool flushFileToDisk(const fs::path& file)
{
#ifdef _WIN32
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    const bool ok = FlushFileBuffers(handle) != 0;
    CloseHandle(handle);
    return ok;
#else
    const int fd = ::open(file.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
#endif
}

fs::path copyDamagedFile(const fs::path& file, std::string& error)
{
    const auto now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);

    std::error_code ec;
    auto target = file;
    target += std::string(".damaged-") + stamp;
    for (int n = 2; fs::exists(target, ec) && n < 1000; ++n)
    {
        target = file;
        target += std::string(".damaged-") + stamp + "-" + std::to_string(n);
    }
    fs::copy_file(file, target, fs::copy_options::none, ec);
    if (ec)
    {
        error = ec.message();
        return {};
    }
    return target;
}

AtomicWriteResult writeFileAtomic(const fs::path& file, std::string_view content, bool keepBackup,
                                  const AtomicWriteFaults* faults)
{
    std::error_code ec;
    if (file.has_parent_path())
    {
        fs::create_directories(file.parent_path(), ec);
        if (ec)
            return failure("io.createFolder", ec.message());
    }

    const auto tmp = tempPathFor(file);
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            return failure("io.openTemp");
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out)
        {
            out.close();
            fs::remove(tmp, ec);
            return failure("io.writeTemp");
        }
    }

    // Durabilidad: los datos del temporal deben estar en disco antes de que el rename haga visible el archivo.
    if (!flushFileToDisk(tmp))
    {
        fs::remove(tmp, ec);
        return failure("io.flushTemp");
    }

    if (faults && faults->beforeRename && !faults->beforeRename(tmp))
        return failure("io.interrupted");

    if (keepBackup && fs::exists(file, ec))
    {
        fs::copy_file(file, backupPathFor(file), fs::copy_options::overwrite_existing, ec);
        if (ec)
        {
            const auto message = ec.message();
            fs::remove(tmp, ec);
            return failure("io.backupFailed", message);
        }
    }

    // En Windows std::filesystem::rename sustituye el destino existente (MoveFileExW con REPLACE_EXISTING).
    renameWithRetry(tmp, file, ec); // WS-365: reintento acotado ante errores pasajeros de Windows
    if (ec)
    {
        const auto message = ec.message();
        fs::remove(tmp, ec);
        return failure("io.renameFailed", message);
    }
    return {true, {}, {}, {}};
}
} // namespace backlinedsp::session_detail
