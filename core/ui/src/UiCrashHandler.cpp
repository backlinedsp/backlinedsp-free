#include "backlinedsp/ui/UiCrashHandler.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <fstream>
#include <typeinfo>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace backlinedsp::ui
{
namespace
{
std::filesystem::path g_logsDirectory;
std::terminate_handler g_previous = nullptr;
bool g_installed = false;
long g_lastWerResult = 0;
constexpr unsigned long kWerFaultReportingNoUi = 32; // WER_FAULT_REPORTING_NO_UI (werapi.h)

long long ownPid()
{
#if defined(_WIN32)
    return static_cast<long long>(GetCurrentProcessId());
#else
    return static_cast<long long>(getpid());
#endif
}

/// `what()` y tipo de la excepción que provocó `terminate` (si la hay). Nunca lanza.
void describeActiveException(std::string& type, std::string& what) noexcept
{
    type = "(ninguna excepci\xC3\xB3n activa: terminate se llam\xC3\xB3 directamente)";
    what.clear();
    try
    {
        if (const auto active = std::current_exception())
        {
            try
            {
                std::rethrow_exception(active);
            }
            catch (const std::exception& error)
            {
                type = typeid(error).name();
                what = error.what();
            }
            catch (...)
            {
                type = "excepci\xC3\xB3n que no deriva de std::exception";
            }
        }
    }
    catch (...)
    {
    }
}

void writeCrashReport() noexcept
{
    try
    {
        std::string type, what;
        describeActiveException(type, what);
        const auto now = std::time(nullptr);
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char stamp[32] = {};
        std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);
        char human[48] = {};
        std::strftime(human, sizeof human, "%Y-%m-%d %H:%M:%S", &local);

        std::error_code ec;
        std::filesystem::create_directories(g_logsDirectory, ec);
        std::ofstream out(g_logsDirectory / uiCrashFileName(stamp), std::ios::binary | std::ios::trunc);
        if (!out)
            return;
        out << "BacklineDSP: la interfaz termin\xC3\xB3 por una excepci\xC3\xB3n sin capturar (std::terminate).\n"
            << "hora (local): " << human << "\n"
            << "pid: " << ownPid() << "\n"
            << "tipo: " << type << "\n"
            << "what: " << what << "\n"
            << "El motor sigue sonando y vuelve a abrir la interfaz (WS-198).\n";
        out.flush();
    }
    catch (...)
    {
    }
}

[[noreturn]] void onTerminate()
{
    writeCrashReport();
    if (g_previous != nullptr && g_previous != &onTerminate)
        g_previous(); // el de siempre: aborta
    std::abort();
}

#if defined(_WIN32)
/// WER_FAULT_REPORTING_NO_UI (= 32, werapi.h). WerGetFlags/WerSetFlags viven en Kernel32 (Vista o posterior); se buscan
/// en tiempo de ejecución para no depender de wer.lib ni del SDK. Conserva los flags que ya tuviera el proceso. Si algo
/// falla, el resultado se anota (stderr y `lastWerResult`) y la app sigue arrancando.
long suppressWerDialog() noexcept
{
    using GetFlags = HRESULT(WINAPI*)(HANDLE, PDWORD);
    using SetFlags = HRESULT(WINAPI*)(DWORD);
    static GetFlags getFlags = nullptr;
    static SetFlags setFlags = nullptr;
    if (const HMODULE kernel = GetModuleHandleW(L"kernel32.dll"))
    {
        getFlags = reinterpret_cast<GetFlags>(reinterpret_cast<void*>(GetProcAddress(kernel, "WerGetFlags")));
        setFlags = reinterpret_cast<SetFlags>(reinterpret_cast<void*>(GetProcAddress(kernel, "WerSetFlags")));
    }
    return applyWerNoUi(
        getFlags == nullptr ? WerGetFlagsFn{}
                            : WerGetFlagsFn([](unsigned long* flags) -> long
                                            { return getFlags(GetCurrentProcess(), reinterpret_cast<PDWORD>(flags)); }),
        setFlags == nullptr ? WerSetFlagsFn{}
                            : WerSetFlagsFn([](unsigned long flags) -> long { return setFlags(flags); }));
}
#endif
} // namespace

long applyWerNoUi(const WerGetFlagsFn& getFlags, const WerSetFlagsFn& setFlags) noexcept
{
    long result = 0;
    try
    {
        if (!setFlags)
            result = -1; // WerSetFlags no existe en este sistema
        else
        {
            unsigned long flags = 0;
            if (getFlags)
                getFlags(&flags); // si falla se parte de 0: no se pierde nada que no se pudiera leer
            result = setFlags(flags | kWerFaultReportingNoUi);
        }
    }
    catch (...)
    {
        result = -2;
    }
    g_lastWerResult = result;
    if (result != 0)
        std::fprintf(stderr, "[ui] WerSetFlags(NO_UI) no se aplico (resultado %ld); la interfaz sigue\n", result);
    return result;
}

long lastWerResult() noexcept
{
    return g_lastWerResult;
}

std::string uiCrashFileName(const std::string& timeText)
{
    return "ui-crash-" + timeText + ".txt";
}

bool installUiCrashHandler(const std::filesystem::path& logsDirectory)
{
    g_logsDirectory = logsDirectory;
    std::error_code ec;
    std::filesystem::create_directories(logsDirectory, ec);
    if (!g_installed)
    {
        g_previous = std::set_terminate(&onTerminate);
        g_installed = true;
#if defined(_WIN32)
        suppressWerDialog();
#endif
    }
    return !ec;
}
} // namespace backlinedsp::ui
