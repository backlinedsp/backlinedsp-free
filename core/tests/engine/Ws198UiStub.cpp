// WS-198 (b): señuelo de interfaz para las pruebas con procesos reales. Programa de consola SIN ventana: lo que el
// motor vigila (y, con un lanzador inyectado, lo que relanza) en lugar de la interfaz real, que ninguna prueba ejecuta.
//
// Uso: backlinedsp-ui-stub [--exit-after-ms=<n>] [--exit-code=<n | 0xHEX>] [--max-life-ms=<n>]
//  - Sin --exit-after-ms espera hasta que lo maten. Nunca vive más de --max-life-ms (120 s por defecto): entonces sale
//  con
//    0, que el motor trata como una salida normal (no relanza nada).
//  - WS198_STUB_EXIT_AFTER_MS hace lo mismo que --exit-after-ms (el lanzador no pasa argumentos).
//  - WS198_STUB_OUT=<archivo> o WS198_STUB_OUT_DIR=<carpeta> (archivo stub-<pid>.txt): al arrancar escribe su pid, sus
//    argumentos, GetStartupInfoW (dwFlags, wShowWindow), el tipo de su stdout y stderr y si ve BACKLINEDSP_ENGINE_TOKEN
//    (nunca su valor). Se escribe en <archivo>.tmp y se renombra: quien lo lee nunca ve un archivo a medias.

#define _CRT_SECURE_NO_WARNINGS

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace
{
long long parseNumber(const char* text, long long fallback)
{
    if (text == nullptr || *text == '\0')
        return fallback;
    char* end = nullptr;
    const auto value = std::strtoull(text, &end, 0); // admite 0x...
    return end != nullptr && *end == '\0' ? static_cast<long long>(value) : fallback;
}

const char* valueOf(const char* arg, const char* prefix)
{
    const auto length = std::strlen(prefix);
    return std::strncmp(arg, prefix, length) == 0 ? arg + length : nullptr;
}

long long currentPid()
{
#if defined(_WIN32)
    return static_cast<long long>(GetCurrentProcessId());
#else
    return static_cast<long long>(getpid());
#endif
}

#if defined(_WIN32)
const char* handleKind(DWORD which)
{
    const HANDLE handle = GetStdHandle(which);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE)
        return "none";
    switch (GetFileType(handle))
    {
    case FILE_TYPE_PIPE:
        return "pipe";
    case FILE_TYPE_CHAR:
        return "char";
    case FILE_TYPE_DISK:
        return "disk";
    default:
        return "unknown";
    }
}
#else
const char* handleKind(int fd)
{
    struct stat info{};
    if (fstat(fd, &info) != 0)
        return "none";
    if (S_ISFIFO(info.st_mode))
        return "pipe";
    if (S_ISSOCK(info.st_mode))
        return "socket";
    if (S_ISCHR(info.st_mode))
        return "char";
    if (S_ISREG(info.st_mode))
        return "disk";
    return "unknown";
}
#endif

void writeReport(const std::string& path, int argc, char** argv)
{
    const std::string temporary = path + ".tmp";
    FILE* out = std::fopen(temporary.c_str(), "wb");
    if (out == nullptr)
        return;
    std::fprintf(out, "pid=%lld\n", currentPid());
    std::fprintf(out, "argc=%d\n", argc - 1);
    std::fprintf(out, "args=");
    for (int i = 1; i < argc; ++i)
        std::fprintf(out, "[%s]", argv[i]);
    std::fprintf(out, "\n");
#if defined(_WIN32)
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    GetStartupInfoW(&startup);
    std::fprintf(out, "startupFlags=0x%08lx\n", static_cast<unsigned long>(startup.dwFlags));
    std::fprintf(out, "useShowWindow=%d\n", (startup.dwFlags & STARTF_USESHOWWINDOW) != 0 ? 1 : 0);
    std::fprintf(out, "showWindow=%u\n", static_cast<unsigned>(startup.wShowWindow));
    std::fprintf(out, "stdout=%s\n", handleKind(STD_OUTPUT_HANDLE));
    std::fprintf(out, "stderr=%s\n", handleKind(STD_ERROR_HANDLE));
    std::fprintf(out, "console=%d\n", GetConsoleWindow() != nullptr ? 1 : 0);
#else
    std::fprintf(out, "stdout=%s\n", handleKind(1));
    std::fprintf(out, "stderr=%s\n", handleKind(2));
    std::fprintf(out, "sid=%lld\n", static_cast<long long>(getsid(0)));
    std::fprintf(out, "pgid=%lld\n", static_cast<long long>(getpgrp()));
#endif
    const char* token = std::getenv("BACKLINEDSP_ENGINE_TOKEN");
    std::fprintf(out, "token=%s\n", token != nullptr && *token != '\0' ? "presente" : "(ninguno)");
    std::fprintf(out, "end=1\n");
    std::fclose(out);
    std::remove(path.c_str());
    std::rename(temporary.c_str(), path.c_str());
}

[[noreturn]] void exitWith(unsigned long long code)
{
    std::fflush(nullptr);
#if defined(_WIN32)
    ExitProcess(static_cast<UINT>(code)); // admite códigos como 0xC0000409
#else
    std::_Exit(static_cast<int>(code & 0xFF));
#endif
}
} // namespace

int main(int argc, char** argv)
{
    long long exitAfterMs = parseNumber(std::getenv("WS198_STUB_EXIT_AFTER_MS"), -1);
    unsigned long long exitCode = 0;
    long long maxLifeMs = 120000;
    for (int i = 1; i < argc; ++i)
    {
        if (const char* v = valueOf(argv[i], "--exit-after-ms="))
            exitAfterMs = parseNumber(v, exitAfterMs);
        else if (const char* c = valueOf(argv[i], "--exit-code="))
            exitCode = static_cast<unsigned long long>(parseNumber(c, 0));
        else if (const char* m = valueOf(argv[i], "--max-life-ms="))
            maxLifeMs = parseNumber(m, maxLifeMs);
    }

    if (const char* file = std::getenv("WS198_STUB_OUT"); file != nullptr && *file != '\0')
        writeReport(file, argc, argv);
    if (const char* dir = std::getenv("WS198_STUB_OUT_DIR"); dir != nullptr && *dir != '\0')
        writeReport(std::string(dir) + "/stub-" + std::to_string(currentPid()) + ".txt", argc, argv);

    const auto started = std::chrono::steady_clock::now();
    for (;;)
    {
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        if (exitAfterMs >= 0 && elapsed >= exitAfterMs)
            exitWith(exitCode);
        if (elapsed >= maxLifeMs)
            exitWith(0); // tope de seguridad: nunca se queda colgado
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
