#pragma once

// WS-123: ayudas de los tests de la ventana del editor con dueño (owned). Sólo Windows.
//
// - TestAppWindow: la «app» de prueba. Ventana de nivel superior propia, en su PROPIO hilo con su bucle de mensajes,
//   como la ventana de la app real, que vive en otro proceso: para el SO, una relación dueña/owned entre hilos
//   distintos une sus colas de entrada igual entre hilos de un proceso que entre procesos. Se crea fuera del escritorio
//   real (en la pantalla virtual del host de editores), se muestra sin activarse, sin animaciones de DWM, y un
//   temporizador de 15 ms la repinta y cuenta los ticks: el mayor hueco entre ticks dice si la app se congela. Nunca
//   toma el primer plano, nunca recibe entrada simulada.
// - Orden Z (isAbove), regla de Alt+Tab y barra de tareas del shell (inAltTab), ventanas que posee una dueña.
// - Captura compuesta: PrintWindow de cada ventana (también de otro proceso) pegada en su sitio y en el orden Z real,
//   de abajo arriba: lo que se vería en esa zona del escritorio virtual.
// - EngineRig: el motor real (EngineImpl) en este hilo, que hace de main del motor (como en WS-115).

#include "TestPlugin.h"
#include "clap/WindowTestGate.h"

#include "../engine/Ws056Support.h"
#include "../protocol/ProtocolTestSupport.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/SessionIo.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "protocol/EngineClient.h"
#include "protocol/Env.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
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

#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

namespace backlinedsp::ws123
{
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;
namespace fs = std::filesystem;

inline double msBetween(Clock::time_point from, Clock::time_point to)
{
    return std::chrono::duration<double, std::milli>(to - from).count();
}

inline std::string fixed(double value, int decimals = 1)
{
    std::ostringstream text;
    text.setf(std::ios::fixed);
    text.precision(decimals);
    text << value;
    return text.str();
}

inline std::string envOr(const char* name, const std::string& fallback)
{
    const auto value = getEnv(name);
    return value.empty() ? fallback : value;
}

#if defined(_WIN32)
inline std::uint64_t handleValue(HWND window)
{
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(window));
}

inline HWND handleOf(std::uint64_t value)
{
    return reinterpret_cast<HWND>(static_cast<std::uintptr_t>(value));
}

inline std::string hexOf(HWND window)
{
    std::ostringstream text;
    text << "0x" << std::hex << handleValue(window);
    return text.str();
}

/// Atiende los mensajes ENVIADOS a este hilo (SendMessage de otro hilo) sin despachar los publicados. La ventana del
/// editor es de este hilo: el SO le envía mensajes al mover, minimizar o destruir a su dueña desde el hilo de la app.
inline void pumpSentMessages()
{
    MSG message;
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
}

/// ¿Está `upper` por encima de `lower` en el orden Z?
inline bool isAbove(HWND upper, HWND lower)
{
    for (HWND w = GetWindow(upper, GW_HWNDNEXT); w != nullptr; w = GetWindow(w, GW_HWNDNEXT))
        if (w == lower)
            return true;
    return false;
}

/// Posición en el orden Z de las ventanas de nivel superior (0 = la de más arriba); -1 si no está.
inline int zIndex(HWND window)
{
    int index = 0;
    for (HWND w = GetTopWindow(nullptr); w != nullptr; w = GetWindow(w, GW_HWNDNEXT), ++index)
        if (w == window)
            return index;
    return -1;
}

/// ¿Es TOPMOST (WS_EX_TOPMOST)?
inline bool isTopmost(HWND window)
{
    return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
}

/// Una ventana en una línea, para los textos de los tests: HWND, clase, ejecutable y pid (sin el título: puede ser una
/// ventana del usuario).
inline std::string describeWindow(HWND window)
{
    wchar_t name[128] = {};
    GetClassNameW(window, name, 128);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    const auto exe = test::processExeName(pid);
    return hexOf(window) + " " + juce::String(name).toStdString() + " de " + (exe.empty() ? std::string("?") : exe) +
           " (pid " + std::to_string(pid) + (pid == GetCurrentProcessId() ? ", este proceso" : "") + ")" +
           (isTopmost(window) ? " TOPMOST" : "");
}

/// Coloca `window` (sin activarla) por encima de la más alta de `targets`; si ya está por encima de todas, no la toca.
/// Es la parte de orden Z de «activar» una ventana. Devuelve qué hizo (para un INFO del test); el texto empieza por
/// «NO quedó encima» si al final `window` no está por encima de todas las `targets`.
///
/// Desde un proceso sin el primer plano, SetWindowPos(HWND_TOP) no hace nada si la ventana tuviera que pasar por encima
/// de la de otra aplicación en primer plano (medido en WS-123: la de VS Code queda por encima de todas las de prueba);
/// colocarla justo debajo de la ventana que hay encima de la más alta sí funciona, salvo (WS-245):
/// - si esa ventana es de un proceso de integridad mayor (el Administrador de tareas elevado), SetWindowPos la rechaza
///   (ERROR_ACCESS_DENIED, UIPI) y no mueve nada: se prueba con la siguiente hacia arriba;
/// - si es TOPMOST, `window` pasaría a ser TOPMOST: nunca se usa como referencia. Al llegar a una TOPMOST (o al
///   principio de la lista) las de prueba están en lo alto de la banda normal, y HWND_TOP las deja justo ahí.
inline std::string moveJustAbove(HWND window, const std::vector<HWND>& targets)
{
    HWND highest = nullptr;
    int best = -1;
    for (HWND target : targets)
        if (const int z = zIndex(target); z >= 0 && (best < 0 || z < best))
        {
            best = z;
            highest = target;
        }
    if (highest == nullptr)
        return "ninguna de las ventanas de destino existe: no se movió";
    if (isAbove(window, highest))
        return "ya estaba encima de " + describeWindow(highest) + ": no se movió";
    constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    const bool wasTopmost = isTopmost(window);
    std::string done;
    std::string refused;
    for (HWND after = GetWindow(highest, GW_HWNDPREV);; after = GetWindow(after, GW_HWNDPREV))
    {
        if (after == window)
            continue;
        if (after == nullptr || (!wasTopmost && isTopmost(after)))
        {
            SetLastError(0);
            const bool ok = SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, flags) != 0;
            const DWORD error = GetLastError();
            done =
                "HWND_TOP (" +
                (after != nullptr ? "la de encima es TOPMOST: " + describeWindow(after) : std::string("no hay más")) +
                ")" + (ok ? std::string() : ", SetWindowPos falló con error " + std::to_string(error));
            break;
        }
        SetLastError(0);
        if (SetWindowPos(window, after, 0, 0, 0, 0, flags) != 0)
        {
            done = "justo debajo de " + describeWindow(after);
            break;
        }
        const DWORD error = GetLastError();
        refused += "; rechazada como referencia " + describeWindow(after) + " con error " + std::to_string(error);
    }
    const bool above = std::all_of(targets.begin(), targets.end(),
                                   [window](HWND target) { return zIndex(target) < 0 || isAbove(window, target); });
    return (above ? std::string() : std::string("NO quedó encima: ")) + done + refused +
           (isTopmost(window) != wasTopmost ? "; cambió su estado TOPMOST" : "");
}

/// Regla del shell para la barra de tareas y Alt+Tab: visible y, o bien WS_EX_APPWINDOW, o bien sin dueño y sin
/// WS_EX_TOOLWINDOW ni WS_EX_NOACTIVATE.
inline bool inAltTab(HWND window)
{
    if (IsWindowVisible(window) == 0)
        return false;
    const auto exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((exStyle & WS_EX_APPWINDOW) != 0)
        return true;
    if ((exStyle & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) != 0)
        return false;
    return GetWindow(window, GW_OWNER) == nullptr;
}

/// Ventanas de nivel superior de OTROS hilos (el motor) cuyo dueño es `owner`. Las del propio hilo de la dueña no
/// cuentan: el SO hace a la ventana activa de un hilo dueña de las ventanas IME de ese hilo ("Default IME",
/// "MSCTFIME UI"), ocultas y suyas.
inline std::vector<HWND> ownedWindowsOf(HWND owner)
{
    struct Search
    {
        HWND owner;
        DWORD ownerThread;
        std::vector<HWND> found;
    } search{owner, GetWindowThreadProcessId(owner, nullptr), {}};
    EnumWindows(
        [](HWND window, LPARAM data) -> BOOL
        {
            auto* s = reinterpret_cast<Search*>(data);
            if (GetWindow(window, GW_OWNER) == s->owner && GetWindowThreadProcessId(window, nullptr) != s->ownerThread)
                s->found.push_back(window);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}

/// Clase, pid y visibilidad de cada ventana, para los mensajes de los tests.
inline std::string describeWindows(const std::vector<HWND>& windows)
{
    std::string text;
    for (HWND w : windows)
    {
        wchar_t name[128] = {};
        GetClassNameW(w, name, 128);
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        text += (text.empty() ? "" : ", ") + juce::String(name).toStdString() + " (pid " + std::to_string(pid) +
                (IsWindowVisible(w) != 0 ? ", visible)" : ", oculta)");
    }
    return text.empty() ? "ninguna" : text;
}

/// Rectángulo físico de un rectángulo lógico de JUCE (la conversión que usa JUCE fuera de las pantallas: la de la más
/// cercana).
inline RECT physicalOf(juce::Rectangle<int> logical)
{
    const auto physical = juce::Desktop::getInstance().getDisplays().logicalToPhysical(logical);
    return RECT{physical.getX(), physical.getY(), physical.getRight(), physical.getBottom()};
}

/// ¿Cae todo `rect` (físico) fuera de las pantallas reales?
inline bool outsideRealDesktop(const RECT& rect)
{
    return MonitorFromRect(&rect, MONITOR_DEFAULTTONULL) == nullptr;
}

//======================================================================================================================
/// Ventana «app» de prueba en su propio hilo (ver la cabecera del archivo).
class TestAppWindow
{
public:
    struct Options
    {
        std::wstring title = L"ws123 app";
        std::wstring label = L"BacklineDSP (ventana de prueba)";
        RECT bounds{}; ///< físico, fuera del escritorio real
        RECT hole{};   ///< físico; vacío = sin hueco dibujado
        COLORREF color = RGB(36, 38, 46);
        bool appWindow = true; ///< estilo de ventana de aplicación normal (barra de título, sale en Alt+Tab)
    };

    struct TickReport
    {
        int ticks = 0;
        double maxGapMs = 0.0;
    };

    struct WinEvent
    {
        Clock::time_point at;
        HWND window = nullptr;
        DWORD event = 0;
    };

    explicit TestAppWindow(Options options) : options_(std::move(options))
    {
        thread_ = std::thread([this] { threadMain(); });
        std::unique_lock<std::mutex> lock(mutex_);
        started_.wait(lock, [this] { return ready_; });
    }

    ~TestAppWindow()
    {
        close();
    }

    TestAppWindow(const TestAppWindow&) = delete;
    TestAppWindow& operator=(const TestAppWindow&) = delete;

    HWND hwnd() const noexcept
    {
        return hwnd_;
    }

    /// Ejecuta `task` en el hilo de la ventana y espera. Mientras, este hilo atiende `pump` (por defecto, sólo los
    /// mensajes enviados). Devuelve lo que tardó `task`, en ms, medido en su hilo.
    double run(std::function<void(HWND)> task, const std::function<void()>& pump = {})
    {
        auto job = std::make_shared<Job>();
        job->task = std::move(task);
        enqueue(job);
        waitUntil([&] { return job->done.load(); }, pump);
        return job->ms;
    }

    /// Como run(), sin esperar.
    void post(std::function<void(HWND)> task)
    {
        auto job = std::make_shared<Job>();
        job->task = std::move(task);
        enqueue(job);
    }

    /// Destruye la ventana (si sigue viva) y termina su hilo, atendiendo `pump` mientras tanto.
    void close(const std::function<void()>& pump = {})
    {
        if (!thread_.joinable())
            return;
        PostThreadMessageW(threadId_, kQuitMessage, 0, 0);
        waitUntil([&] { return finished_.load(); }, pump);
        thread_.join();
    }

    /// Ticks del temporizador entre `from` y `to` y el mayor hueco (contando los bordes del intervalo).
    TickReport ticksBetween(Clock::time_point from, Clock::time_point to) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        TickReport report;
        auto previous = from;
        for (const auto& tick : ticks_)
            if (tick >= from && tick <= to)
            {
                ++report.ticks;
                report.maxGapMs = std::max(report.maxGapMs, msBetween(previous, tick));
                previous = tick;
            }
        report.maxGapMs = std::max(report.maxGapMs, msBetween(previous, to));
        return report;
    }

    int paints() const
    {
        return paints_.load();
    }

    /// WM_ACTIVATEAPP recibidos (activaciones de la app por el SO).
    int activateAppCount() const
    {
        return activateApp_.load();
    }

    /// Un WM_ACTIVATEAPP recibido: `active` (la app se activa o se desactiva) y el proceso del otro hilo.
    struct Activation
    {
        Clock::time_point at;
        bool active = false;
        DWORD otherPid = 0;
    };

    /// Un cambio de primer plano del sistema (EVENT_SYSTEM_FOREGROUND).
    struct ForegroundChange
    {
        Clock::time_point at;
        HWND window = nullptr;
        DWORD pid = 0;
    };

    /// Resumen de WM_ACTIVATEAPP y de cambios de primer plano desde `from`: cuántos, de qué procesos y si los
    /// WM_ACTIVATEAPP casan con cambios de primer plano reales (de o hacia un proceso de `ours`).
    std::string activationReport(Clock::time_point from, const std::vector<DWORD>& ours) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto name = [&](DWORD pid)
        {
            if (std::find(ours.begin(), ours.end(), pid) != ours.end())
                return pid == GetCurrentProcessId() ? std::string("este proceso")
                                                    : "motor (pid " + std::to_string(pid) + ")";
            const auto exe = test::processExeName(pid);
            return (exe.empty() ? std::string("pid ") + std::to_string(pid) : exe);
        };
        int on = 0;
        int off = 0;
        std::string text = "WM_ACTIVATEAPP: ";
        std::string list;
        for (const auto& a : activations_)
            if (a.at >= from)
            {
                (a.active ? on : off) += 1;
                if (list.size() < 600)
                    list += std::string(list.empty() ? "" : ", ") + (a.active ? "+" : "-") + name(a.otherPid);
            }
        text += std::to_string(on) + " de activación y " + std::to_string(off) + " de desactivación (" +
                (list.empty() ? std::string("ninguno") : list) + "); cambios de primer plano del sistema: ";
        std::string changes;
        int count = 0;
        for (const auto& f : foreground_)
            if (f.at >= from)
            {
                ++count;
                if (changes.size() < 600)
                    changes += std::string(changes.empty() ? "" : " -> ") + name(f.pid);
            }
        return text + std::to_string(count) + (changes.empty() ? std::string() : " (" + changes + ")");
    }

    /// Vigila EVENT_OBJECT_SHOW/HIDE de `window` (de cualquier proceso) desde el hilo de la ventana.
    void watch(HWND window)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        watched_.insert(window);
    }

    std::vector<WinEvent> events() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return events_;
    }

    /// Eventos SHOW (`show` = true) u HIDE de `window` desde `from`.
    int countEvents(HWND window, bool show, Clock::time_point from) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const DWORD wanted = show ? EVENT_OBJECT_SHOW : EVENT_OBJECT_HIDE;
        return static_cast<int>(std::count_if(events_.begin(), events_.end(), [&](const WinEvent& e)
                                              { return e.window == window && e.event == wanted && e.at >= from; }));
    }

private:
    static constexpr UINT kRunMessage = WM_APP + 0x123;
    static constexpr UINT kQuitMessage = WM_APP + 0x124;
    static constexpr UINT_PTR kTimerId = 0x123;

    struct Job
    {
        std::function<void(HWND)> task;
        std::atomic<bool> done{false};
        double ms = 0.0;
    };

    void enqueue(const std::shared_ptr<Job>& job)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            jobs_.push_back(job);
        }
        PostThreadMessageW(threadId_, kRunMessage, 0, 0);
    }

    static void waitUntil(const std::function<bool()>& done, const std::function<void()>& pump)
    {
        while (!done())
        {
            if (pump)
                pump();
            else
            {
                pumpSentMessages();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
    }

    static const wchar_t* className()
    {
        static const wchar_t* kClass = L"WS123TestAppWindow";
        static std::once_flag once;
        std::call_once(once,
                       []
                       {
                           WNDCLASSEXW windowClass{};
                           windowClass.cbSize = sizeof(windowClass);
                           windowClass.lpfnWndProc = &TestAppWindow::windowProc;
                           windowClass.hInstance = GetModuleHandleW(nullptr);
                           windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)) /* IDC_ARROW */;
                           windowClass.lpszClassName = kClass;
                           RegisterClassExW(&windowClass);
                       });
        return kClass;
    }

    void threadMain()
    {
        threadId_ = GetCurrentThreadId();
        // Mismo contexto de DPI que JUCE (por monitor v2): las coordenadas físicas casan con las de las ventanas del
        // motor.
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        MSG message;
        PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // crea la cola antes de avisar
        const auto& b = options_.bounds;
        const DWORD style = options_.appWindow ? (WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN) : (WS_POPUP | WS_CLIPCHILDREN);
        hwnd_ = CreateWindowExW(0, className(), options_.title.c_str(), style, b.left, b.top, b.right - b.left,
                                b.bottom - b.top, nullptr, nullptr, GetModuleHandleW(nullptr), this);
        if (hwnd_ != nullptr)
        {
            const BOOL disable = TRUE; // sin animaciones de DWM al mostrar, minimizar o restaurar (sólo esta ventana)
            DwmSetWindowAttribute(hwnd_, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
            SetTimer(hwnd_, kTimerId, 15, nullptr);
            SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                         SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        }
        current() = this;
        HWINEVENTHOOK hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE, nullptr, &TestAppWindow::onWinEvent,
                                             0, 0, WINEVENT_OUTOFCONTEXT);
        // Cambios de primer plano de todo el sistema (sólo lectura), para saber a qué responde cada WM_ACTIVATEAPP.
        HWINEVENTHOOK foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                                       &TestAppWindow::onWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ready_ = true;
        }
        started_.notify_all();
        bool quit = false;
        while (!quit && GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            if (message.hwnd == nullptr && message.message == kRunMessage)
            {
                runJobs();
                continue;
            }
            if (message.hwnd == nullptr && message.message == kQuitMessage)
            {
                runJobs();
                quit = true;
                continue;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (hook != nullptr)
            UnhookWinEvent(hook);
        if (foregroundHook != nullptr)
            UnhookWinEvent(foregroundHook);
        if (hwnd_ != nullptr && IsWindow(hwnd_) != 0)
            DestroyWindow(hwnd_);
        // Lo que quede en la cola (WM_DESTROY y compañía) ya se atendió dentro de DestroyWindow.
        current() = nullptr;
        finished_ = true;
    }

    void runJobs()
    {
        for (;;)
        {
            std::shared_ptr<Job> job;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (jobs_.empty())
                    return;
                job = jobs_.front();
                jobs_.pop_front();
            }
            const auto start = Clock::now();
            job->task(hwnd_);
            job->ms = msBetween(start, Clock::now());
            job->done = true;
        }
    }

    static TestAppWindow*& current()
    {
        thread_local TestAppWindow* window = nullptr;
        return window;
    }

    static void CALLBACK onWinEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD)
    {
        auto* self = current();
        if (self != nullptr && event == EVENT_SYSTEM_FOREGROUND)
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->foreground_.push_back(ForegroundChange{Clock::now(), window, pid});
            return;
        }
        if (self == nullptr || window == nullptr || object != OBJID_WINDOW || child != CHILDID_SELF)
            return;
        std::lock_guard<std::mutex> lock(self->mutex_);
        if (self->watched_.count(window) != 0)
            self->events_.push_back(WinEvent{Clock::now(), window, event});
    }

    void paint(HDC dc)
    {
        RECT client{};
        GetClientRect(hwnd_, &client);
        HBRUSH background = CreateSolidBrush(options_.color);
        FillRect(dc, &client, background);
        DeleteObject(background);
        const int dpi = static_cast<int>(GetDpiForWindow(hwnd_));
        HFONT font =
            CreateFontW(-MulDiv(11, dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        auto* previousFont = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(236, 236, 236));
        RECT text = client;
        text.left += MulDiv(14, dpi, 96);
        text.top += MulDiv(10, dpi, 96);
        const auto label = options_.label + L"   ·   HWND " + std::to_wstring(handleValue(hwnd_)) + L"   ·   ticks " +
                           std::to_wstring(tickCount_.load());
        DrawTextW(dc, label.c_str(), -1, &text, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        if (options_.hole.right > options_.hole.left)
        {
            POINT corners[2] = {{options_.hole.left, options_.hole.top}, {options_.hole.right, options_.hole.bottom}};
            ScreenToClient(hwnd_, &corners[0]);
            ScreenToClient(hwnd_, &corners[1]);
            RECT hole{corners[0].x, corners[0].y, corners[1].x, corners[1].y};
            HBRUSH holeFill = CreateSolidBrush(RGB(20, 21, 26));
            FillRect(dc, &hole, holeFill);
            DeleteObject(holeFill);
            HBRUSH frame = CreateSolidBrush(RGB(120, 170, 255));
            FrameRect(dc, &hole, frame);
            DeleteObject(frame);
            RECT caption = hole;
            caption.left += MulDiv(10, dpi, 96);
            caption.top += MulDiv(8, dpi, 96);
            SetTextColor(dc, RGB(120, 170, 255));
            DrawTextW(dc, L"hueco del editor (aquí va la ventana del motor, owned)", -1, &caption,
                      DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(dc, previousFont);
        DeleteObject(font);
    }

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_NCCREATE)
        {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<TestAppWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self == nullptr)
            return DefWindowProcW(window, message, wParam, lParam);
        switch (message)
        {
        case WM_TIMER:
            if (wParam == kTimerId)
            {
                {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    self->ticks_.push_back(Clock::now());
                }
                ++self->tickCount_;
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(window, &ps);
            self->paint(dc);
            EndPaint(window, &ps);
            ++self->paints_;
            return 0;
        }
        case WM_PRINTCLIENT:
            self->paint(reinterpret_cast<HDC>(wParam));
            return 0;
        case WM_ACTIVATEAPP:
        {
            ++self->activateApp_;
            DWORD otherPid = 0;
            const auto otherThread = static_cast<DWORD>(lParam);
            if (HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, otherThread); thread != nullptr)
            {
                otherPid = GetProcessIdOfThread(thread);
                CloseHandle(thread);
            }
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->activations_.push_back(Activation{Clock::now(), wParam != FALSE, otherPid});
            break;
        }
        case WM_CLOSE:
            return 0; // la cierra el test, nunca el usuario
        case WM_DESTROY:
            KillTimer(window, kTimerId);
            break;
        default:
            break;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    Options options_;
    std::thread thread_;
    DWORD threadId_ = 0;
    HWND hwnd_ = nullptr;
    mutable std::mutex mutex_;
    std::condition_variable started_;
    bool ready_ = false;
    std::atomic<bool> finished_{false};
    std::deque<std::shared_ptr<Job>> jobs_;
    std::vector<Clock::time_point> ticks_;
    std::atomic<int> tickCount_{0};
    std::atomic<int> paints_{0};
    std::atomic<int> activateApp_{0};
    std::vector<Activation> activations_;
    std::vector<ForegroundChange> foreground_;
    std::set<HWND> watched_;
    std::vector<WinEvent> events_;
};

/// Trae `window` (sin activarla) por encima de la más alta de `targets`, desde su propio hilo, y devuelve qué hizo (ver
/// moveJustAbove).
inline std::string bringAbove(TestAppWindow& window, std::vector<HWND> targets, const std::function<void()>& pump = {})
{
    std::string done; // lo escribe el hilo de la ventana; run() espera a que termine
    window.run([&done, targets = std::move(targets)](HWND w) { done = moveJustAbove(w, targets); }, pump);
    return done;
}

//======================================================================================================================
// Medida de la app mientras main del motor está bloqueado
//======================================================================================================================
/// Resultado de una operación de la app mientras main del motor está bloqueado.
struct BlockedRun
{
    double busyMs = 0.0;    ///< cuánto estuvo main ocupado (visto desde fuera)
    double opMs = -1.0;     ///< lo que tardó la operación de la app (-1 = ninguna)
    int ticks = 0;          ///< ticks de 15 ms de la app durante el bloqueo
    double maxGapMs = 0.0;  ///< mayor hueco entre ticks durante el bloqueo
    int paints = 0;         ///< WM_PAINT de la app durante el bloqueo
    bool detected = false;  ///< se vio a main ocupado
    double helperMs = -1.0; ///< WS-123 (QA): lo que tardó `helper` en su hilo auxiliar (-1 = ninguno)
};

/// `trigger` (en este hilo) provoca que main del motor se bloquee (cargar un plugin). Un hilo vigía mira si main
/// responde (SendMessageTimeout de 20 ms a la ventana del editor, también de otro proceso) y apunta cuándo se ocupa y
/// cuándo se libera. Un hilo planificador, `opDelayMs` después de verlo ocupado, ejecuta `op` en el hilo de la app (que
/// sigue con su bucle y su temporizador) y `helper` en el propio planificador, que es un hilo auxiliar de la app, no el
/// de mensajes: con `helperFirst`, primero `helper` y, cuando vuelve, `op`; si no, los dos a la vez. Mientras, este
/// hilo llama a `pump` (bombear el motor en proceso, o esperar) hasta que el vigía vea a main libre otra vez.
inline BlockedRun measureWhileBlocked(TestAppWindow& app, HWND editor, const std::function<void()>& trigger,
                                      const std::function<void()>& pump, std::function<void(HWND)> op,
                                      int opDelayMs = 200, std::function<void()> helper = {}, bool helperFirst = true)
{
    BlockedRun run;
    std::atomic<bool> armed{false};
    std::atomic<bool> stop{false};
    std::atomic<bool> busySeen{false};
    std::atomic<bool> watcherDone{false};
    std::atomic<bool> schedulerDone{false};
    Clock::time_point busyAt{};
    Clock::time_point busyEnd{};
    std::atomic<bool> opDone{op == nullptr};
    std::atomic<double> opMs{-1.0};
    std::atomic<double> helperMs{-1.0};
    struct Done
    {
        std::atomic<bool>& flag;
        ~Done()
        {
            flag = true;
        }
    };
    std::thread watcher(
        [&]
        {
            const Done done{watcherDone};
            const auto responsive = [&]
            {
                DWORD_PTR result = 0;
                return SendMessageTimeoutW(editor, WM_NULL, 0, 0, SMTO_NORMAL, 20, &result) != 0;
            };
            while (!armed && !stop)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            const auto deadline = Clock::now() + std::chrono::seconds(10);
            while (!stop && responsive() && Clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if (stop || Clock::now() >= deadline)
                return;
            busyAt = Clock::now() - std::chrono::milliseconds(20);
            run.detected = true;
            busySeen = true;
            while (!stop && !responsive())
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            busyEnd = Clock::now();
        });
    std::thread scheduler(
        [&]
        {
            const Done done{schedulerDone};
            while (!busySeen && !watcherDone && !stop)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (!busySeen)
            {
                opDone = true;
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(opDelayMs));
            const auto runHelper = [&]
            {
                const auto start = Clock::now();
                helper();
                helperMs = msBetween(start, Clock::now());
            };
            if (helper && helperFirst)
                runHelper();
            if (op)
                app.post(
                    [&, op](HWND w)
                    {
                        const auto start = Clock::now();
                        op(w);
                        opMs = msBetween(start, Clock::now());
                        opDone = true;
                    });
            if (helper && !helperFirst)
                runHelper();
        });
    const int paintsBefore = app.paints();
    armed = true;
    trigger();
    // La carga puede bloquear main dentro de la orden o en un mantenimiento posterior: se espera a que el vigía vea a
    // main libre otra vez y a que la operación de la app y el hilo auxiliar terminen.
    const auto deadline = Clock::now() + std::chrono::seconds(20);
    while ((!watcherDone || !opDone || !schedulerDone) && Clock::now() < deadline)
        pump();
    stop = true;
    watcher.join();
    scheduler.join();
    run.paints = app.paints() - paintsBefore;
    run.opMs = opMs;
    run.helperMs = helperMs;
    if (run.detected && busyEnd > busyAt)
    {
        run.busyMs = msBetween(busyAt, busyEnd);
        const auto ticks = app.ticksBetween(busyAt, busyEnd);
        run.ticks = ticks.ticks;
        run.maxGapMs = ticks.maxGapMs;
    }
    return run;
}

inline std::string describe(const std::string& label, const BlockedRun& run)
{
    return "[06] ws123 riesgo main bloqueado | " + label + " | main ocupado " + fixed(run.busyMs) +
           " ms | operación de la app " + (run.opMs < 0 ? std::string("-") : fixed(run.opMs) + " ms") +
           " | ticks de 15 ms durante el bloqueo " + std::to_string(run.ticks) + ", mayor hueco " +
           fixed(run.maxGapMs) + " ms | WM_PAINT " + std::to_string(run.paints) +
           (run.helperMs < 0 ? std::string() : " | hilo auxiliar " + fixed(run.helperMs) + " ms");
}

//======================================================================================================================
// Captura compuesta
//======================================================================================================================
/// PrintWindow de `window` a una imagen (con `clientOnly`, sólo el área cliente). Vacía si falla o sale negra.
inline juce::Image printWindow(HWND window, bool clientOnly, RECT& placedAt)
{
    RECT rect{};
    if (clientOnly)
    {
        GetClientRect(window, &rect);
        POINT origin{0, 0};
        ClientToScreen(window, &origin);
        OffsetRect(&rect, origin.x, origin.y);
    }
    else
        GetWindowRect(window, &rect);
    placedAt = rect;
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0)
        return {};
    HDC screen = GetDC(nullptr);
    HDC memoryDc = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto* previous = SelectObject(memoryDc, bitmap);
    const UINT flags = 2u /* PW_RENDERFULLCONTENT */ | (clientOnly ? 1u /* PW_CLIENTONLY */ : 0u);
    const bool printed = PrintWindow(window, memoryDc, flags) != 0;
    GdiFlush();
    juce::Image image(juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
    bool anyLight = false;
    {
        juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
        const auto* source = static_cast<const std::uint8_t*>(bits);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto* pixel = source + (static_cast<std::size_t>(y) * width + x) * 4;
                anyLight = anyLight || pixel[0] > 8 || pixel[1] > 8 || pixel[2] > 8;
                data.setPixelColour(x, y, juce::Colour(pixel[2], pixel[1], pixel[0], static_cast<std::uint8_t>(255)));
            }
    }
    SelectObject(memoryDc, previous);
    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screen);
    return printed && anyLight ? image : juce::Image{};
}

/// Lo que se vería en la zona de `windows` (físico): cada ventana visible pegada en su sitio, de abajo arriba según el
/// orden Z real del SO; las ocultas no salen. `notes` va como pie. true si se escribió el PNG.
inline bool captureComposite(const std::vector<HWND>& windows, const fs::path& file, const std::string& notes = {})
{
    std::vector<HWND> visible;
    for (HWND w = GetTopWindow(nullptr); w != nullptr; w = GetWindow(w, GW_HWNDNEXT)) // de arriba abajo
        if (std::find(windows.begin(), windows.end(), w) != windows.end() && IsWindowVisible(w) != 0 &&
            IsIconic(w) == 0)
            visible.push_back(w);
    RECT area{};
    bool first = true;
    for (HWND w : windows)
    {
        if (IsWindow(w) == 0)
            continue;
        RECT r{};
        GetWindowRect(w, &r);
        if (IsIconic(w) != 0 || r.right - r.left <= 0)
            continue;
        if (first)
            area = r;
        else
            UnionRect(&area, &area, &r);
        first = false;
    }
    if (first)
        return false;
    constexpr int margin = 24;
    constexpr int footer = 64;
    InflateRect(&area, margin, margin);
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    // De software: con la imagen nativa (Direct2D) lo dibujado sólo llega a los píxeles al destruir el Graphics.
    juce::Image canvas(juce::Image::ARGB, width, height + footer, true, juce::SoftwareImageType());
    auto graphics = std::make_unique<juce::Graphics>(canvas);
    auto& g = *graphics;
    g.fillAll(juce::Colour(0xff4a5160));                         // «escritorio»
    for (auto it = visible.rbegin(); it != visible.rend(); ++it) // de abajo arriba
    {
        RECT placed{};
        auto image = printWindow(*it, false, placed);
        if (!image.isValid())
            image = printWindow(*it, true, placed);
        if (!image.isValid())
        {
            RECT r{};
            GetWindowRect(*it, &r);
            g.setColour(juce::Colours::black);
            const int left = static_cast<int>(r.left - area.left);
            const int top = static_cast<int>(r.top - area.top);
            g.fillRect(left, top, static_cast<int>(r.right - r.left), static_cast<int>(r.bottom - r.top));
            g.setColour(juce::Colours::red);
            g.drawText("(sin captura)", left + 8, top + 8, 300, 24, juce::Justification::topLeft);
            continue;
        }
        g.drawImageAt(image, static_cast<int>(placed.left - area.left), static_cast<int>(placed.top - area.top));
    }
    g.setColour(juce::Colour(0xff1d1f24));
    g.fillRect(0, height, width, footer);
    g.setColour(juce::Colours::white);
    g.setFont(juce::Font(juce::FontOptions(18.0f)));
    g.drawFittedText(juce::String::fromUTF8(notes.c_str()), 12, height + 4, width - 24, footer - 8,
                     juce::Justification::centredLeft, 3);
    graphics.reset();
    const juce::File output(juce::String(file.wstring().c_str()));
    output.deleteFile();
    juce::FileOutputStream stream(output);
    juce::PNGImageFormat png;
    return stream.openedOk() && png.writeImageToStream(canvas, stream);
}
#endif // _WIN32

//======================================================================================================================
// Motor real en este hilo
//======================================================================================================================
using FormatsFactory = std::function<std::vector<std::unique_ptr<PluginFormat>>()>;

/// Formatos con el TestPlugin (editor de 800x500 redimensionable que pinta) que tarda `instantiateDelayMs` en
/// instanciarse en main (WS-112): bloquea main del motor durante un plugin.load.
inline FormatsFactory slowTestPluginFormats(int instantiateDelayMs)
{
    return [instantiateDelayMs]
    {
        test::TestPlugin::Options options;
        options.editorWidth = 800;
        options.editorHeight = 500;
        options.editorResizable = true;
        options.editorPaints = true;
        options.instantiateDelayMs = instantiateDelayMs;
        std::vector<std::unique_ptr<PluginFormat>> list;
        list.push_back(std::make_unique<test::TestPluginFormat>(PluginFormatId::Vst3, options));
        return list;
    };
}

/// Conecta `client` al motor que corre en este hilo (bombeándolo mientras tanto).
template <typename Pump>
bool connectClient(EngineClient& client, std::uint16_t port, const std::string& token, ClientKind kind,
                   const std::string& name, Pump pump, int timeoutSeconds = 5)
{
    EngineClient::Options options;
    options.port = port;
    options.token = token;
    options.kind = kind;
    options.name = name;
    std::atomic<bool> done{false};
    bool connected = false;
    std::thread connector(
        [&]
        {
            connected = client.connect(options, std::chrono::seconds(timeoutSeconds));
            done = true;
        });
    while (!done)
        pump();
    connector.join();
    return connected;
}

/// Motor real (EngineImpl) con audio simulado en el hilo del test, que es main y bombea motor y JUCE a la vez.
struct EngineRig
{
    /// `configure` (WS-249 a): retoca las opciones del motor antes de crearlo (p. ej. el observador de la comprobación
    /// de `dirty`).
    EngineRig(audio_detail::ScopedJuceRuntime& juceIn, const fs::path& sessionFile, FormatsFactory formats,
              EditorDisplayProvider displays, int connectTimeoutSeconds = 5,
              const std::function<void(EngineOptions&)>& configure = {})
        : juce(juceIn)
    {
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = sessionFile;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.autosave = false;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        options.audio = EngineAudioMode::Device;
        options.audioEngineFactory = [] { return audio_detail::createSimulatedAudioEngine({}); };
        if (formats)
            options.pluginFormats = std::move(formats);
        options.editorDisplayProvider = std::move(displays);
        if (configure)
            configure(options);
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        token = discovery->token;
        // La UI local: el result de editor.open lleva `window` y se acepta `ownerWindow`.
        REQUIRE(connectClient(
            client, started.port, token, ClientKind::DesktopUi, "ws123", [this] { pumpOnce(); },
            connectTimeoutSeconds));
    }

    ~EngineRig()
    {
        client.close();
        if (engine)
        {
            engine->stop();
            engine.reset();
        }
    }

    EngineRig(const EngineRig&) = delete;
    EngineRig& operator=(const EngineRig&) = delete;

    void pumpOnce()
    {
        engine->pump();
        juce.runFor(1);
    }

    void pumpFor(int ms)
    {
        const auto end = Clock::now() + std::chrono::milliseconds(ms);
        while (Clock::now() < end)
            pumpOnce();
    }

    Result callOn(EngineClient& on, const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = on.sendCommand(command);
        const auto deadline = Clock::now() + std::chrono::seconds(60);
        while (Clock::now() < deadline)
        {
            pumpOnce();
            while (auto message = on.receive(std::chrono::milliseconds(0)))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                if (seen)
                    seen->push_back(std::move(*message));
            }
        }
        FAIL("sin result de " << serialize(ClientMessage{CommandEnvelope{0, command}}));
        return {};
    }

    Result call(const Command& command)
    {
        return callOn(client, command);
    }

    json state()
    {
        std::vector<ServerMessage> seen;
        callOn(client, StateGet{}, &seen);
        for (const auto& message : seen)
            if (const auto* full = std::get_if<StateFull>(&message))
                return json::parse(full->state);
        FAIL("state.get sin state.full");
        return {};
    }

    json editor(const std::string& nodeId)
    {
        const auto doc = state();
        if (!doc.contains("editors") || !doc["editors"].contains(nodeId))
            return nullptr;
        return doc["editors"][nodeId];
    }

    audio_detail::ScopedJuceRuntime& juce;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::string token;
    EngineClient client;
};

/// Sesión con un canal y los plugins `refs` en cadena (pl1, pl2...), con audio simulado.
inline fs::path writeSession(const fs::path& dir, const std::vector<PluginRef>& refs, const std::string& name)
{
    SessionModel session;
    session.id = name;
    session.name = "WS-123 " + name;
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    std::vector<std::uint32_t> chain;
    for (std::size_t i = 0; i < refs.size(); ++i)
    {
        chain.push_back(static_cast<std::uint32_t>(i + 1));
        session.plugins.push_back(ws056::pluginModel(static_cast<std::uint32_t>(i + 1), refs[i]));
    }
    session.channels = {ws056::channel(1, {1, 2}, {1, 2}, chain)};
    session.nextId = {2, static_cast<std::uint32_t>(refs.size() + 1), 1, 1};
    const auto file = dir / (name + ".wstage");
    REQUIRE(saveSessionFile(file, session, false).ok);
    return file;
}

/// Catálogo con la descripción del TestPlugin (un archivo falso), como lo dejaría el escáner.
inline void seedTestPluginCatalog(const fs::path& dataDir)
{
    scan_detail::CatalogImpl catalog(dataDir / "plugins");
    REQUIRE(catalog.load());
    const auto file = dataDir / "fake-plugins" / "WS TestPlugin.vst3";
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "ws123";
    catalog.store(file, scan_detail::fileSignature(file), {test::testPluginDescription()});
    REQUIRE(catalog.save());
}

/// Pantalla virtual del host de editores a la derecha de todas las reales (píxeles lógicos de JUCE): 2400 x 1460
/// útiles. El hueco de la app, la otra ventana y los flotantes caben en ella.
inline std::vector<EditorDisplay> virtualDisplays()
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 600;
    std::vector<EditorDisplay> displays(1);
    displays[0] = {base, 100, 2400, 1500, base, 100, 2400, 1460, 1.0, true};
    return displays;
}
} // namespace backlinedsp::ws123
