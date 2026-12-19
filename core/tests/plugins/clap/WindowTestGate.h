#pragma once

// Guarda de ventanas para los tests de editores (WS-014 b; regla del proyecto tras el incidente del 2026-10-23). Antes
// de cada apertura de una ventana de prueba se comprueba:
//   1. el primer plano por pid: este proceso, ninguna ventana o un anfitrión de las sesiones de agentes (terminales,
//      VS Code, Claude) o la pantalla de bloqueo. Cualquier otra aplicación del usuario (TouchDesigner, Reaper, un
//      navegador...) bloquea;
//   2. la inactividad del usuario (GetLastInputInfo): al menos WS_GUI_TESTS_MIN_IDLE_S segundos (3 por defecto) sin
//      teclado ni ratón, para no abrir nada mientras el usuario trabaja.
// WS-125: ForegroundWatch y NoForegroundSteal (al final) vigilan además el primer plano DURANTE la prueba y hacen
// fallar el test si una ventana nuestra se lo quitó a una aplicación ajena. WS_GUI_TESTS=0 desactiva todas las ventanas
// de prueba. Sólo lee estado del sistema: nunca simula entrada ni toca el foco. Fuera de Windows no hay ventanas de
// prueba.

#include "protocol/Env.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/interfaces/catch_interfaces_capture.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace backlinedsp::test
{
inline unsigned long foregroundPid()
{
#if defined(_WIN32)
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid;
#else
    return 0;
#endif
}

inline unsigned long thisPid()
{
#if defined(_WIN32)
    return GetCurrentProcessId();
#else
    return 0;
#endif
}

/// Nombre en minúsculas del ejecutable de un proceso ("code.exe"); vacío si no se puede leer.
inline std::string processExeName(unsigned long pid)
{
#if defined(_WIN32)
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (process == nullptr)
        return {};
    std::wstring path(1024, L'\0');
    auto size = static_cast<DWORD>(path.size());
    std::string name;
    if (QueryFullProcessImageNameW(process, 0, path.data(), &size) != 0)
    {
        path.resize(size);
        const auto utf8 = std::filesystem::path(path).filename().u8string();
        name.assign(utf8.begin(), utf8.end());
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }
    CloseHandle(process);
    return name;
#else
    (void)pid;
    return {};
#endif
}

/// Segundos desde la última entrada de teclado o ratón del usuario; -1 si no se sabe.
inline double userIdleSeconds()
{
#if defined(_WIN32)
    LASTINPUTINFO info{};
    info.cbSize = sizeof(info);
    if (GetLastInputInfo(&info) == 0)
        return -1.0;
    return static_cast<double>(GetTickCount() - info.dwTime) / 1000.0;
#else
    return -1.0;
#endif
}

/// ¿Es del usuario la ventana en primer plano? Vacío si no (este proceso, ninguna, un anfitrión de agentes o la
/// pantalla de bloqueo); si sí, la descripción para el SKIP.
inline std::string foregroundUserApp()
{
    const auto pid = foregroundPid();
    if (pid == 0 || pid == thisPid())
        return {};
    const auto exe = processExeName(pid);
    static constexpr std::array<std::string_view, 11> kAgentHosts{
        "code.exe",   "windowsterminal.exe", "openconsole.exe", "conhost.exe", "mintty.exe",
        "bash.exe",   "powershell.exe",      "pwsh.exe",        "cmd.exe",     "claude.exe",
        "lockapp.exe"};
    if (!exe.empty() && std::find(kAgentHosts.begin(), kAgentHosts.end(), exe) != kAgentHosts.end())
        return {};
    return "en primer plano " + (exe.empty() ? std::string("un proceso sin nombre legible") : exe) + " (pid " +
           std::to_string(pid) + ")";
}

/// WS-231: el proceso en primer plano ahora, para el motivo de un SKIP («primer plano: exe (pid N)»); incluye los
/// anfitriones de agentes y este proceso, que `foregroundUserApp` deja pasar.
inline std::string foregroundDescription()
{
    const auto pid = foregroundPid();
    if (pid == 0)
        return "primer plano: ninguna ventana";
    const auto exe = processExeName(pid);
    return "primer plano: " + (exe.empty() ? std::string("un proceso sin nombre legible") : exe) + " (pid " +
           std::to_string(pid) + (pid == thisPid() ? ", este proceso" : "") + ")";
}

/// Inactividad mínima exigida antes de abrir una ventana de prueba, en segundos.
inline double minimumIdleSeconds()
{
    const auto text = getEnv("WS_GUI_TESTS_MIN_IDLE_S");
    if (text.empty())
        return 3.0;
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    return end != text.c_str() && value >= 0.0 ? value : 3.0;
}

/// WS-367: marcador con el que empieza el motivo cuando la guarda NO deja abrir por una aplicación ajena en primer
/// plano o por la actividad del usuario. `tools/build.sh` cuenta por él las pruebas omitidas por la guarda de ventanas.
/// El interruptor explícito (`WS_GUI_TESTS=0`) y «sin ventanas fuera de Windows» no lo llevan.
inline constexpr const char* kWindowGuardMarker = "[guarda-ventanas]";

/// Motivo para no abrir una ventana de prueba ahora; vacío si se puede (ver la cabecera).
inline std::string windowTestBlocker()
{
#if defined(_WIN32)
    if (getEnv("WS_GUI_TESTS") == "0")
        return "WS_GUI_TESTS=0";
    if (auto app = foregroundUserApp(); !app.empty())
        return std::string(kWindowGuardMarker) + " " + app;
    const double idle = userIdleSeconds();
    const double minimum = minimumIdleSeconds();
    if (idle >= 0.0 && idle < minimum)
    {
        std::ostringstream text;
        text << std::fixed << std::setprecision(1) << kWindowGuardMarker << " el usuario usó teclado o ratón hace "
             << idle << " s (< " << minimum << " s); " << foregroundDescription();
        return text.str();
    }
    return {};
#else
    return "sin ventanas de prueba fuera de Windows (la GUI de ws-test.clap es Win32)";
#endif
}
//======================================================================================================================
// WS-125: vigilancia del primer plano durante la prueba
//======================================================================================================================
// Con el usuario inactivo más de ForegroundLockTimeout (200 s en el equipo del usuario), Windows deja que cualquier
// proceso tome el primer plano: una ventana de prueba o un editor que se active se lo quita a la aplicación del usuario
// aunque la guarda de arriba se cumpliera al abrir. ForegroundWatch registra el primer plano al empezar y cada cambio
// (un hilo con EVENT_SYSTEM_FOREGROUND, sólo lectura); NoForegroundSteal hace fallar el test si alguna ventana nuestra
// tomó el primer plano de una aplicación ajena sin que el usuario tocara el equipo.

/// ms de ForegroundLockTimeout (SPI_GETFOREGROUNDLOCKTIMEOUT); -1 si no se puede leer.
inline long foregroundLockTimeoutMs()
{
#if defined(_WIN32)
    DWORD value = 0;
    if (SystemParametersInfoW(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &value, 0) == 0)
        return -1;
    return static_cast<long>(value);
#else
    return -1;
#endif
}

/// Último instante de entrada del usuario (GetLastInputInfo, ms de GetTickCount); 0 si no se sabe.
inline unsigned long lastInputTick()
{
#if defined(_WIN32)
    LASTINPUTINFO info{};
    info.cbSize = sizeof(info);
    return GetLastInputInfo(&info) != 0 ? info.dwTime : 0;
#else
    return 0;
#endif
}

/// Un cambio de primer plano visto por ForegroundWatch.
struct ForegroundChange
{
    double atMs = 0.0;     ///< desde que empezó la vigilancia
    unsigned long pid = 0; ///< proceso de la ventana que pasa a primer plano
    std::string exe;
    std::string windowClass;
    std::string title;
    bool ours = false;       ///< de este proceso o de uno registrado con addOwnPid (un motor hijo)
    std::uint64_t hwnd = 0;  ///< la ventana (para atribuir el cambio a una ventana concreta)
    std::uint64_t owner = 0; ///< su dueña (GW_OWNER), 0 si no tiene
    unsigned long exStyle = 0;
};

/// Vigila el primer plano mientras vive (ver arriba). @thread any @owner valor @blocking no
class ForegroundWatch
{
public:
    ForegroundWatch()
    {
        start_ = std::chrono::steady_clock::now();
        startInput_ = lastInputTick();
        idleAtStart_ = userIdleSeconds();
        lockTimeoutMs_ = foregroundLockTimeoutMs();
#if defined(_WIN32)
        initialPid_ = foregroundPid();
        initialExe_ = processExeName(initialPid_);
        thread_ = std::thread([this] { run(); });
        std::unique_lock<std::mutex> lock(mutex_);
        ready_.wait(lock, [this] { return started_; });
#endif
    }

    ~ForegroundWatch()
    {
        stop();
    }

    ForegroundWatch(const ForegroundWatch&) = delete;
    ForegroundWatch& operator=(const ForegroundWatch&) = delete;

    /// Otro proceso nuestro (p. ej. el motor lanzado como hijo): sus ventanas cuentan como nuestras.
    void addOwnPid(unsigned long pid)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ownPids_.push_back(pid);
    }

    /// Deja de vigilar (idempotente) y apunta si el usuario tocó el equipo mientras tanto.
    void stop()
    {
#if defined(_WIN32)
        if (thread_.joinable())
        {
            PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
            thread_.join();
            endInput_ = lastInputTick();
            finalPid_ = foregroundPid();
            finalExe_ = processExeName(finalPid_);
        }
#endif
        stopped_ = true;
    }

    /// ¿Era de una aplicación ajena el primer plano al empezar? (sin primer plano o nuestro: nada que robar)
    bool initialForeign() const
    {
        return initialPid_ != 0 && !isOurs(initialPid_);
    }

    /// Cambios del primer plano a ventanas nuestras con el inicial en una aplicación ajena: robos.
    int stolen() const
    {
        if (!initialForeign())
            return 0;
        std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<int>(
            std::count_if(changes_.begin(), changes_.end(), [](const ForegroundChange& c) { return c.ours; }));
    }

    /// Episodios de robo: desde que una ventana nuestra toma el primer plano hasta que pasa a otra ajena. «Devuelto»
    /// si vuelve a la aplicación inicial en kQuickReturnMs o menos (lo hace el guardián del motor); «robo» si tarda
    /// más, si va a otra aplicación o si no vuelve durante la vigilancia.
    static constexpr double kQuickReturnMs = 100.0;
    struct StealEpisodes
    {
        int returned = 0;
        int kept = 0;
        double longestReturnMs = 0.0;
    };

    StealEpisodes stealEpisodes() const
    {
        StealEpisodes episodes;
        if (!initialForeign())
            return episodes;
        std::lock_guard<std::mutex> lock(mutex_);
        bool inEpisode = false;
        double start = 0.0;
        for (const auto& c : changes_)
        {
            if (c.ours)
            {
                if (!inEpisode)
                    start = c.atMs;
                inEpisode = true;
                continue;
            }
            if (!inEpisode)
                continue;
            inEpisode = false;
            const double took = c.atMs - start;
            if (c.pid == initialPid_ && took <= kQuickReturnMs)
            {
                ++episodes.returned;
                episodes.longestReturnMs = std::max(episodes.longestReturnMs, took);
            }
            else
                ++episodes.kept;
        }
        if (inEpisode)
            ++episodes.kept;
        return episodes;
    }

    /// ¿Acabó el primer plano en una ventana nuestra o en ninguna, habiendo empezado en una aplicación ajena? (una
    /// activación rechazada a medias puede dejar el primer plano sin nadie, sin aviso EVENT_SYSTEM_FOREGROUND)
    bool lostAtEnd() const
    {
        return initialForeign() && stopped_ && (finalPid_ == 0 || isOurs(finalPid_));
    }

    /// ¿Hubo entrada del usuario durante la vigilancia? Entonces los cambios pueden ser suyos.
    bool userActed() const
    {
        return startInput_ != 0 && endInput_ != 0 && endInput_ != startInput_;
    }

    /// ¿Estaba abierta la «ventana de robo» al empezar (inactividad mayor que ForegroundLockTimeout)?
    bool stealWindowOpen() const
    {
        return lockTimeoutMs_ >= 0 && idleAtStart_ * 1000.0 > static_cast<double>(lockTimeoutMs_);
    }

    std::vector<ForegroundChange> changes() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return changes_;
    }

    /// Informe de una línea más una por cambio (como mucho 40).
    std::string report() const
    {
        std::ostringstream text;
        const auto list = changes();
        text << std::fixed << std::setprecision(1)
             << "primer plano al empezar: " << (initialExe_.empty() ? std::string("?") : initialExe_) << " (pid "
             << initialPid_ << "); inactividad " << idleAtStart_ << " s; ForegroundLockTimeout " << lockTimeoutMs_
             << " ms; ventana de robo abierta " << (stealWindowOpen() ? "sí" : "no") << "; cambios " << list.size()
             << ", a ventanas nuestras " << stolen() << " (robos " << stealEpisodes().kept
             << ", devueltos en <= " << kQuickReturnMs << " ms " << stealEpisodes().returned << ")"
             << "; primer plano al terminar: " << (finalExe_.empty() ? std::string("ninguno") : finalExe_) << " (pid "
             << finalPid_ << ")" << (lostAtEnd() ? " PERDIDO" : "")
             << (userActed() ? "; el usuario usó el equipo durante la prueba" : "");
        int shown = 0;
        for (const auto& c : list)
            if (++shown <= 40)
                text << "\n  t+" << c.atMs << " ms -> " << (c.ours ? "NUESTRA " : "") << c.exe << " (pid " << c.pid
                     << ") clase " << c.windowClass << " «" << c.title << "» hwnd 0x" << std::hex << c.hwnd
                     << " dueña 0x" << c.owner << " exStyle 0x" << c.exStyle << std::dec;
        return text.str();
    }

private:
    bool isOurs(unsigned long pid) const
    {
        if (pid == thisPid())
            return true;
        std::lock_guard<std::mutex> lock(mutex_);
        return std::find(ownPids_.begin(), ownPids_.end(), pid) != ownPids_.end();
    }

#if defined(_WIN32)
    static ForegroundWatch*& current()
    {
        thread_local ForegroundWatch* watch = nullptr;
        return watch;
    }

    static void CALLBACK onEvent(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD)
    {
        auto* self = current();
        if (self == nullptr || window == nullptr)
            return;
        ForegroundChange change;
        change.atMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - self->start_).count();
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        change.pid = pid;
        change.exe = processExeName(pid);
        wchar_t buffer[160] = {};
        GetClassNameW(window, buffer, 160);
        change.windowClass = narrow(buffer);
        buffer[0] = 0;
        GetWindowTextW(window, buffer, 160);
        change.title = narrow(buffer);
        change.ours = self->isOurs(pid);
        change.hwnd = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(window));
        change.owner = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(GetWindow(window, GW_OWNER)));
        change.exStyle = static_cast<unsigned long>(GetWindowLongPtrW(window, GWL_EXSTYLE));
        std::lock_guard<std::mutex> lock(self->mutex_);
        self->changes_.push_back(std::move(change));
    }

    static std::string narrow(const wchar_t* text)
    {
        const auto utf8 = std::filesystem::path(text).u8string();
        return std::string(utf8.begin(), utf8.end());
    }

    void run()
    {
        threadId_ = GetCurrentThreadId();
        MSG message;
        PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // crea la cola antes de avisar
        current() = this;
        HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                             &ForegroundWatch::onEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = true;
        }
        ready_.notify_all();
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
            DispatchMessageW(&message);
        if (hook != nullptr)
            UnhookWinEvent(hook);
        current() = nullptr;
    }

    std::thread thread_;
    DWORD threadId_ = 0;
    std::condition_variable ready_;
    bool started_ = false;
#endif

    std::chrono::steady_clock::time_point start_;
    unsigned long startInput_ = 0;
    unsigned long endInput_ = 0;
    double idleAtStart_ = -1.0;
    long lockTimeoutMs_ = -1;
    unsigned long initialPid_ = 0;
    std::string initialExe_;
    unsigned long finalPid_ = 0;
    bool stopped_ = false;
    std::string finalExe_;
    mutable std::mutex mutex_;
    std::vector<unsigned long> ownPids_;
    std::vector<ForegroundChange> changes_;
};

/// Al principio de un test con ventanas: vigila el primer plano y, al terminar el test (o la sección), escribe el
/// informe («[fg] ...») y hace FAIL_CHECK si una ventana nuestra tomó el primer plano de una aplicación ajena sin
/// entrada del usuario. Con entrada del usuario durante la prueba, sólo avisa (los cambios pueden ser suyos).
class NoForegroundSteal
{
    static constexpr double kQuickReturnMs = ForegroundWatch::kQuickReturnMs;

public:
    explicit NoForegroundSteal(std::string label) : label_(std::move(label))
    {
    }

    ~NoForegroundSteal()
    {
        watch_.stop();
        const auto text = watch_.report();
        std::cout << "[fg] " << label_ << " | " << text << std::endl;
        // WS-125, opción (a) aprobada el 2026-11-07: falla un robo (una ventana nuestra se queda con el
        // primer plano más de kQuickReturnMs, o lo pasa a otra aplicación) o acabar con el primer plano nuestro o de
        // nadie; un cambio devuelto a la aplicación inicial en kQuickReturnMs o menos (la primera activación del
        // proceso, que el gancho WH_CBT del guardián no alcanza) sólo avisa y queda en el informe.
        const auto episodes = watch_.stealEpisodes();
        const bool stolen = episodes.kept > 0 || watch_.lostAtEnd();
        if (stolen && !watch_.userActed())
            FAIL_CHECK("WS-125: una ventana nuestra tomó el primer plano de una aplicación ajena (" << label_
                                                                                                    << "): " << text);
        else if (stolen)
            WARN("WS-125: cambios de primer plano con entrada del usuario durante la prueba (" << label_ << ")");
        else if (episodes.returned > 0)
            WARN("WS-125: " << episodes.returned << " cambio(s) de primer plano devuelto(s) en <= " << kQuickReturnMs
                            << " ms por el guardián (" << label_ << ")");
    }

    NoForegroundSteal(const NoForegroundSteal&) = delete;
    NoForegroundSteal& operator=(const NoForegroundSteal&) = delete;

    ForegroundWatch& watch() noexcept
    {
        return watch_;
    }

private:
    std::string label_;
    ForegroundWatch watch_;
};
} // namespace backlinedsp::test

/// WS-125: al principio de un test con ventanas (después de la primera guarda): vigila el primer plano hasta el final
/// del test. La variable `wsNoForegroundSteal` permite registrar otro proceso nuestro (`.watch().addOwnPid(pid)`).
#define WS_NO_FOREGROUND_STEAL()                                                                                       \
    ::backlinedsp::test::NoForegroundSteal wsNoForegroundSteal(::Catch::getResultCapture().getCurrentTestName())
