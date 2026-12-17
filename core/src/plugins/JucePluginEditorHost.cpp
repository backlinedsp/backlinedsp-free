#include "plugins/JucePluginEditorHost.h"

#include "plugins/EditorWindow.h" // WS-115: kEditorMinWindowWidth
#include "protocol/Env.h"         // WS-230 (b): getAppEnv

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <future>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace backlinedsp::plugins_detail
{
namespace
{
/// Tras abrir o mostrar un editor sin petición de foco, durante cuánto tiempo se devuelve el primer plano si este
/// proceso se queda con él sin un clic del usuario en la ventana. Ajustar tras WS-032.
constexpr int kForegroundGuardMs = 3000;
constexpr int kForegroundGuardPollMs = 10;

/// Diferencia máxima, en píxeles lógicos por eje, para dar por «a pantalla completa» una ventana que cubre el área
/// útil: un editor CLAP redondea su tamaño a pasos (adjust_size) y puede quedar unos píxeles por debajo.
constexpr int kFullscreenTolerance = 16;

struct Rect
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

long long overlapArea(const Rect& a, const Rect& b)
{
    const long long w = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
    const long long h = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
    return w > 0 && h > 0 ? w * h : 0;
}

Rect totalOf(const EditorDisplay& d)
{
    return {d.x, d.y, d.width, d.height};
}

Rect userOf(const EditorDisplay& d)
{
    return {d.userX, d.userY, d.userWidth, d.userHeight};
}

std::vector<EditorDisplay> desktopDisplays()
{
    std::vector<EditorDisplay> out;
    for (const auto& d : juce::Desktop::getInstance().getDisplays().displays)
    {
        EditorDisplay display;
        display.x = d.totalArea.getX();
        display.y = d.totalArea.getY();
        display.width = d.totalArea.getWidth();
        display.height = d.totalArea.getHeight();
        display.userX = d.userArea.getX();
        display.userY = d.userArea.getY();
        display.userWidth = d.userArea.getWidth();
        display.userHeight = d.userArea.getHeight();
        display.scale = d.scale;
        display.primary = d.isMain;
        out.push_back(display);
    }
    return out;
}

int primaryIndex(const std::vector<EditorDisplay>& displays)
{
    for (std::size_t i = 0; i < displays.size(); ++i)
        if (displays[i].primary)
            return static_cast<int>(i);
    return 0;
}

/// Pantalla donde está `window`: la que más se le solapa; si no toca ninguna, la más cercana a su centro.
int displayIndexFor(const Rect& window, const std::vector<EditorDisplay>& displays)
{
    int best = -1;
    long long bestOverlap = 0;
    for (std::size_t i = 0; i < displays.size(); ++i)
        if (const auto overlap = overlapArea(window, totalOf(displays[i])); overlap > bestOverlap)
        {
            bestOverlap = overlap;
            best = static_cast<int>(i);
        }
    if (best >= 0)
        return best;
    const long long cx = window.x + window.w / 2;
    const long long cy = window.y + window.h / 2;
    long long bestDistance = std::numeric_limits<long long>::max();
    best = 0;
    for (std::size_t i = 0; i < displays.size(); ++i)
    {
        const long long dx = displays[i].x + displays[i].width / 2 - cx;
        const long long dy = displays[i].y + displays[i].height / 2 - cy;
        if (dx * dx + dy * dy < bestDistance)
        {
            bestDistance = dx * dx + dy * dy;
            best = static_cast<int>(i);
        }
    }
    return best;
}

/// Guarda de primer plano (Windows) para editores abiertos o mostrados sin petición de foco. WS-012 CA3 midió que el
/// proceso motor hereda el permiso de primer plano de quien lo lanzó y que entonces cualquier activación de una ventana
/// suya (BringWindowToTop, SetParent de la vista del plugin...) le da el primer plano. Se arma ANTES de crear o mostrar
/// la ventana; durante kForegroundGuardMs, si este proceso tiene el primer plano sin un clic del usuario sobre la
/// ventana vigilada (o una ventana suya, como la flotante de un plugin CLAP), se lo devuelve a la ventana que lo tenía.
/// Un clic del usuario la desarma.
class ForegroundGuard final : private juce::Timer
{
public:
    ~ForegroundGuard() override
    {
        stopTimer();
    }

    /// Recuerda la ventana en primer plano si es de otro proceso y empieza a vigilar.
    void arm()
    {
#if JUCE_WINDOWS
        auto* previous = GetForegroundWindow();
        DWORD pid = 0;
        GetWindowThreadProcessId(previous, &pid);
        previous_ = (previous != nullptr && pid != GetCurrentProcessId()) ? previous : nullptr;
        startedTick_ = GetTickCount();
        armed_ = previous_ != nullptr;
        if (armed_)
            startTimer(kForegroundGuardPollMs);
        else
            stopTimer();
#endif
    }

    void disarm()
    {
        armed_ = false;
        stopTimer();
    }

    /// Ventana nativa de nivel superior cuyo clic desarma la guarda (nullptr mientras no exista). No toma la propiedad.
    void watch(void* nativeWindow) noexcept
    {
        window_ = nativeWindow;
    }

    /// Si está armada y este proceso tiene el primer plano sin un clic del usuario en la ventana vigilada, lo devuelve.
    /// true si lo devolvió.
    bool refuse()
    {
#if JUCE_WINDOWS
        if (!armed_)
            return false;
        if (GetTickCount() - startedTick_ > static_cast<DWORD>(kForegroundGuardMs))
        {
            disarm();
            return false;
        }
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid != GetCurrentProcessId())
            return false;
        if (userIsClickingWatchedWindow())
        {
            disarm(); // el usuario la está tomando: la activación es suya
            return false;
        }
        auto* previous = static_cast<HWND>(previous_);
        if (IsWindow(previous) == 0)
        {
            disarm();
            return false;
        }
        ++refused_;
        SetForegroundWindow(previous); // permitido: este proceso es ahora el de primer plano
        return true;
#else
        return false;
#endif
    }

    /// Veces que devolvió el primer plano (diagnóstico y tests).
    std::uint32_t refusedCount() const noexcept
    {
        return refused_;
    }

private:
    void timerCallback() override
    {
        refuse();
    }

#if JUCE_WINDOWS
    /// Botón del ratón pulsado con el cursor sobre la ventana vigilada o una ventana que ella posee (lectura de estado,
    /// sin simular nada).
    bool userIsClickingWatchedWindow() const
    {
        if (window_ == nullptr)
            return false;
        const bool buttonDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 ||
                                (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0 ||
                                (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
        if (!buttonDown)
            return false;
        POINT point{};
        if (GetCursorPos(&point) == 0)
            return false;
        auto* under = WindowFromPoint(point);
        const auto* watched = static_cast<HWND>(window_);
        return under != nullptr &&
               (GetAncestor(under, GA_ROOT) == watched || GetAncestor(under, GA_ROOTOWNER) == watched);
    }
#endif

    void* window_ = nullptr;
    void* previous_ = nullptr;
    std::uint32_t startedTick_ = 0;
    bool armed_ = false;
    std::uint32_t refused_ = 0;
};

/// WS-125: guardián del primer plano de todo el proceso, en dos capas.
/// - Prevención (hilo de mensajes): un gancho WH_CBT del hilo (sin DLL, sólo las ventanas de este hilo) rechaza
///   HCBT_ACTIVATE de una ventana nuestra mientras el primer plano es de otra aplicación, salvo que lo haya pedido el
///   cliente (bringToFront: allowFor) o el usuario (foregroundGuardianActs). WS-012 CA3 midió que el proceso hereda el
///   permiso de primer plano de quien lo lanzó; entonces cualquier activación (SetFocus de la vista del plugin,
///   SetWindowPos sin SWP_NOACTIVATE, la ventana recreada de WS-115/WS-126, Windows activando otra ventana nuestra al
///   ocultar la activa) se lo quita a la aplicación del usuario.
///   WS-133: mientras se crea o se muestra un editor sin petición de foco (CreationScope), las ventanas de nivel
///   superior que nacen en el hilo llevan WS_EX_NOACTIVATE (la del editor y la temporal con la que JUCE incrusta la
///   vista VST3, ViewComponent::inner) y se les quita al terminar el último ámbito.
/// - Reacción: un gancho EVENT_SYSTEM_FOREGROUND (fuera de contexto) recuerda la última ventana ajena con el primer
///   plano y, si a pesar de todo una ventana nuestra lo toma sin motivo (la primera activación del proceso, que
///   Windows concede antes del gancho WH_CBT; una ventana de otro hilo del plugin), se lo devuelve; como mucho
///   kMaxReturnsPerSecond devoluciones por segundo (nunca una pelea sin fin). Corre en el hilo de mensajes. WS-133
///   probó a hacerla en un hilo auxiliar propio (helperReturn, sólo diagnóstico): con main bloqueado,
///   SetForegroundWindow desde un hilo que no es el del primer plano no lo devuelve, así que no sirve de red y no está
///   activa por defecto.
/// Las ventanas que el usuario activa con Alt+Tab o la barra de tareas son activaciones suyas (entrada reciente).
/// @thread main (salvo la reacción, en su hilo) @owner proceso (cuenta de referencias: acquire/release por host)
/// @blocking no
class ForegroundKeeper
{
public:
    static constexpr int kMaxReturnsPerSecond = 10;
    static constexpr std::size_t kMaxLogLines = 64;

    /// WS-133: mientras vive (hilo de mensajes), las ventanas de nivel superior que se crean en el hilo nacen sin
    /// activación (WS_EX_NOACTIVATE); se les quita al terminar el último ámbito. `active` false: no hace nada.
    class CreationScope
    {
    public:
        explicit CreationScope(bool active) : active_(active)
        {
            if (active_)
                ++state().creating;
        }

        ~CreationScope()
        {
            if (active_ && --state().creating == 0)
            {
#if JUCE_WINDOWS
                clearMarks();
#endif
            }
        }

        CreationScope(const CreationScope&) = delete;
        CreationScope& operator=(const CreationScope&) = delete;

    private:
        bool active_;
    };

    static void acquire()
    {
        ++state().users;
        ensureHooks();
    }

    /// Instala los ganchos si aún no lo están, hay algún host, alguna capa activa, no lo apaga el entorno
    /// (BACKLINEDSP_NO_FOREGROUND_GUARDIAN=1) y éste es el hilo de mensajes (el host puede nacer antes que el
    /// MessageManager; se vuelve a intentar antes de crear o mostrar cada editor).
    static void ensureHooks()
    {
#if JUCE_WINDOWS
        auto& s = state();
        if (s.users <= 0 || installed() || (!s.preventEnabled && !s.returnEnabled) || disabledByEnvironment())
            return;
        auto* messages = juce::MessageManager::getInstanceWithoutCreating();
        if (messages == nullptr || !messages->isThisTheMessageThread())
            return; // sin hilo de mensajes no hay ventanas que vigilar
        auto* current = GetForegroundWindow();
        s.lastForeign = isOurs(current) ? nullptr : current;
        s.hookThread = GetCurrentThreadId();
        s.cbt = SetWindowsHookExW(WH_CBT, &ForegroundKeeper::onCbt, nullptr, s.hookThread);
        if (s.helperReturn)
            startHelper();
        else
            s.hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                     &ForegroundKeeper::onEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
#endif
    }

    /// Quita los ganchos y para el hilo de la reacción. Sólo desde el hilo que los instaló (UnhookWinEvent lo exige);
    /// desde otro no hace nada. Los avisos que lleguen después sólo tocan el estado estático (no hay punteros a hosts).
    static void removeHooks()
    {
#if JUCE_WINDOWS
        auto& s = state();
        if (!installed() || GetCurrentThreadId() != s.hookThread)
            return;
        if (s.hook != nullptr)
            UnhookWinEvent(s.hook);
        if (s.cbt != nullptr)
            UnhookWindowsHookEx(s.cbt);
        stopHelper();
        s.hook = nullptr;
        s.cbt = nullptr;
        s.hookThread = 0;
        s.nobodyCheckPending = false; // un aviso encolado puede perderse si el MessageManager se va antes
#endif
    }

    static bool hooksInstalled()
    {
#if JUCE_WINDOWS
        return installed();
#else
        return false;
#endif
    }

    static void release()
    {
        auto& s = state();
        if (s.users <= 0 || --s.users > 0)
            return;
#if JUCE_WINDOWS
        reclaim(); // lo que dejó el último cierre, antes de quitar los ganchos
        removeHooks();
#endif
    }

    /// El cliente pidió el primer plano (bringToFront): durante `ms` las activaciones son suyas.
    static void allowFor(int ms)
    {
#if JUCE_WINDOWS
        state().allowUntil = GetTickCount() + static_cast<DWORD>(ms);
#else
        (void)ms;
#endif
    }

    /// Si ahora mismo tiene el primer plano una ventana de este proceso sin motivo, lo devuelve. Tras ocultar o
    /// destruir una ventana (Windows activa otra en ese momento): sin esperar al aviso del gancho.
    static void reclaim()
    {
#if JUCE_WINDOWS
        if (installed())
            handle(GetForegroundWindow());
#endif
    }

    static std::uint32_t returned()
    {
        return state().returned;
    }

    static std::uint32_t prevented()
    {
        return state().prevented;
    }

    static std::uint32_t markedNoActivate()
    {
        return state().marked;
    }

    /// Fija las dos capas; con las dos apagadas quita los ganchos (y los vuelve a poner al encender alguna).
    static void setLayers(bool prevent, bool giveBack)
    {
        state().preventEnabled = prevent;
        state().returnEnabled = giveBack;
        if (!prevent && !giveBack)
            removeHooks();
        else
            ensureHooks();
    }

    /// WS-133 (diagnóstico y tests): ventanas nuevas sin activación mientras se crea un editor; reacción en el hilo
    /// auxiliar (true) o en el de mensajes (false). Con los ganchos puestos, cambiar el hilo los vuelve a poner.
    static void setExperiment(bool noActivateWhileCreating, bool helperReturn)
    {
        auto& s = state();
        s.noActivateWhileCreating = noActivateWhileCreating;
        if (s.helperReturn == helperReturn)
            return;
#if JUCE_WINDOWS
        const bool wasInstalled = installed();
        removeHooks();
        s.helperReturn = helperReturn;
        if (wasInstalled)
            ensureHooks();
#else
        s.helperReturn = helperReturn;
#endif
    }

    static bool preventionEnabled()
    {
        return state().preventEnabled;
    }

    static bool returnEnabled()
    {
        return state().returnEnabled;
    }

    static std::vector<std::string> takeLog()
    {
        std::lock_guard<std::mutex> lock(state().logMutex);
        return std::exchange(state().log, {});
    }

    static void appendLog(std::string line)
    {
        auto& s = state();
        std::lock_guard<std::mutex> lock(s.logMutex);
        if (s.log.size() >= kMaxLogLines)
            s.log.erase(s.log.begin());
        s.log.push_back(std::move(line));
    }

private:
    struct State
    {
        ~State()
        {
            if (helper.joinable())
                helper.detach(); // fin del proceso con un host vivo: el hilo muere con él
        }

#if JUCE_WINDOWS
        HWINEVENTHOOK hook = nullptr; ///< reacción en el hilo de mensajes (helperReturn false)
        HHOOK cbt = nullptr;
        DWORD hookThread = 0; ///< el hilo que los instaló (el de mensajes)
        std::atomic<HWND> lastForeign{nullptr};
        std::atomic<DWORD> allowUntil{0};
        DWORD windowStart = 0; ///< con reactionMutex
        DWORD helperThreadId = 0;
        std::vector<HWND> markedWindows; ///< hilo de mensajes
#endif
        std::thread helper; ///< reacción en su hilo (helperReturn true)
        std::mutex reactionMutex;
        std::mutex logMutex;
        int users = 0;
        int creating = 0; ///< ámbitos de creación abiertos (hilo de mensajes)
        int inWindow = 0; ///< con reactionMutex
        std::atomic<std::uint32_t> returned{0};
        std::atomic<std::uint32_t> prevented{0};
        std::atomic<std::uint32_t> marked{0};
        std::atomic<bool> returnEnabled{true};
        std::atomic<bool> preventEnabled{true};
        bool noActivateWhileCreating = true;
        bool helperReturn = false; ///< WS-133: sólo diagnóstico (ver arriba)
        bool nobodyCheckPending = false;
        std::vector<std::string> log; ///< con logMutex
    };

    static State& state()
    {
        static State s;
        return s;
    }

#if JUCE_WINDOWS
    static bool installed()
    {
        auto& s = state();
        return s.hook != nullptr || s.cbt != nullptr || s.helper.joinable();
    }

    static bool disabledByEnvironment()
    {
        return getAppEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN") == "1";
    }

    static bool isOurs(HWND window)
    {
        if (window == nullptr)
            return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        return pid == GetCurrentProcessId();
    }

    static bool allowed()
    {
        return static_cast<LONG>(state().allowUntil.load() - GetTickCount()) > 0;
    }

    /// WS-133: la reacción en un hilo propio con su cola de mensajes (los avisos fuera de contexto llegan a la cola
    /// del hilo que puso el gancho). Arranca y para desde el hilo de mensajes.
    static void startHelper()
    {
        auto& s = state();
        std::promise<DWORD> ready;
        auto started = ready.get_future();
        s.helper = std::thread(
            [promise = std::move(ready)]() mutable
            {
                MSG message;
                PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // crea la cola antes de avisar
                HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                                     &ForegroundKeeper::onEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
                promise.set_value(GetCurrentThreadId());
                while (GetMessageW(&message, nullptr, 0, 0) > 0)
                    DispatchMessageW(&message);
                if (hook != nullptr)
                    UnhookWinEvent(hook);
            });
        s.helperThreadId = started.get();
    }

    static void stopHelper()
    {
        auto& s = state();
        if (!s.helper.joinable())
            return;
        PostThreadMessageW(s.helperThreadId, WM_QUIT, 0, 0);
        s.helper.join();
        s.helperThreadId = 0;
    }

    /// WS-133: ventana de nivel superior que nace en el hilo durante un ámbito de creación: sin activación hasta que
    /// termine.
    static void markWhileCreating(HWND window, CBT_CREATEWNDW* create)
    {
        auto& s = state();
        if (s.creating <= 0 || !s.noActivateWhileCreating || window == nullptr || create == nullptr ||
            create->lpcs == nullptr || (create->lpcs->style & WS_CHILD) != 0)
            return;
        const auto exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
        if ((exStyle & WS_EX_NOACTIVATE) != 0)
            return; // ya la llevaba: no es nuestra para quitarla
        create->lpcs->dwExStyle |= WS_EX_NOACTIVATE;
        SetWindowLongPtrW(window, GWL_EXSTYLE, exStyle | WS_EX_NOACTIVATE);
        s.markedWindows.push_back(window);
        ++s.marked;
    }

    static void clearMarks()
    {
        for (auto* window : std::exchange(state().markedWindows, {}))
            if (IsWindow(window) != 0)
                SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) & ~WS_EX_NOACTIVATE);
    }

    /// Lo que se sabe ahora (lectura de estado; nunca se simula nada). `foreign`: la ventana ajena que tenía el
    /// primer plano.
    static ForegroundActivation observe(bool enabled, HWND foreign)
    {
        ForegroundActivation activation;
        activation.enabled = enabled;
        activation.foreignForeground = foreign != nullptr && !isOurs(foreign) && IsWindow(foreign) != 0;
        activation.clientAsked = allowed();
        LASTINPUTINFO input{};
        input.cbSize = sizeof(input);
        if (GetLastInputInfo(&input) != 0)
            activation.msSinceInput = GetTickCount() - input.dwTime;
        POINT point{};
        const bool button = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 ||
                            (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0 ||
                            (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
        activation.buttonDownOverOurs =
            button && GetCursorPos(&point) != 0 && isOurs(GetAncestor(WindowFromPoint(point), GA_ROOT));
        return activation;
    }

    static std::string describe(HWND window)
    {
        if (window == nullptr)
            return "ninguna";
        wchar_t title[120] = {};
        GetWindowTextW(window, title, 120);
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        std::string exe;
        if (auto* process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); process != nullptr)
        {
            wchar_t path[MAX_PATH] = {};
            DWORD size = MAX_PATH;
            if (QueryFullProcessImageNameW(process, 0, path, &size) != 0)
                exe = juce::File(juce::String(path)).getFileName().toStdString();
            CloseHandle(process);
        }
        return (exe.empty() ? std::string("?") : exe) + " (pid " + std::to_string(pid) + ") «" +
               juce::String(title).toStdString() + "»";
    }

    /// Prevención (gancho WH_CBT): true si la activación de `window` debe rechazarse.
    static bool refuseActivation(HWND window)
    {
        auto& s = state();
        if (window == nullptr)
            return false;
        auto* foreground = GetForegroundWindow();
        if (!foregroundGuardianActs(observe(s.preventEnabled, foreground)))
            return false;
        s.lastForeign = foreground;
        ++s.prevented;
        if (!s.nobodyCheckPending && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        {
            // Si el SO ya movió el primer plano a esta cola antes de preguntar, sin ventana activa se quedaría sin
            // nadie: se devuelve a la ajena en el siguiente mensaje.
            s.nobodyCheckPending = true;
            juce::MessageManager::callAsync(
                []
                {
                    auto& st = state();
                    st.nobodyCheckPending = false;
                    auto* target = st.lastForeign.load();
                    if (GetForegroundWindow() == nullptr && target != nullptr && IsWindow(target) != 0)
                        SetForegroundWindow(target);
                });
        }
        return true;
    }

    /// Reacción: una ventana pasó a primer plano (hilo de la reacción, o main en reclaim()).
    static void handle(HWND window)
    {
        auto& s = state();
        if (window == nullptr)
            return;
        if (!isOurs(window))
        {
            s.lastForeign = window;
            return;
        }
        std::lock_guard<std::mutex> lock(s.reactionMutex);
        auto* target = s.lastForeign.load();
        if (target == nullptr || IsWindowVisible(target) == 0 ||
            !foregroundGuardianActs(observe(s.returnEnabled, target)))
            return;
        const DWORD now = GetTickCount();
        if (now - s.windowStart > 1000)
        {
            s.windowStart = now;
            s.inWindow = 0;
        }
        if (++s.inWindow > kMaxReturnsPerSecond)
            return;
        ++s.returned;
        SetForegroundWindow(target); // permitido: este proceso tiene ahora el primer plano
        appendLog("Una ventana del motor tomó el primer plano sin petición del cliente ni gesto del usuario: " +
                  describe(window) + "; se devolvió a " + describe(target));
    }

    static void CALLBACK onEvent(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD)
    {
        handle(window);
    }

    static LRESULT CALLBACK onCbt(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HCBT_ACTIVATE && refuseActivation(reinterpret_cast<HWND>(wParam)))
            return 1; // no se activa: el primer plano se queda en la aplicación del usuario
        if (code == HCBT_CREATEWND)
            markWhileCreating(reinterpret_cast<HWND>(wParam), reinterpret_cast<CBT_CREATEWNDW*>(lParam));
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }
#endif
};
} // namespace

bool foregroundGuardianActs(const ForegroundActivation& activation) noexcept
{
    if (!activation.enabled || !activation.foreignForeground || activation.clientAsked)
        return false;
    if (activation.buttonDownOverOurs || activation.msSinceInput < kForegroundUserInputMs)
        return false; // gesto del usuario (cualquier entrada reciente, ratón o teclado): la activación es suya
    return true;
}

//======================================================================================================================
// WS-183: ceder el primer plano a la dueña antes de destruir u ocultar la ventana de un editor (ver la cabecera)
//======================================================================================================================
namespace
{
/// WS-264 (a): hasEditor() es código del plugin; si lanza, cuenta como sin editor (el motor ya avisó con
/// `plugin.exception` al preguntarlo para el estado o para editor.open). @thread main
bool hasEditorNoThrow(const HostedPluginInstance& instance)
{
    try
    {
        return instance.hasEditor();
    }
    catch (...)
    {
        return false;
    }
}

/// Pasos como mucho al subir por la cadena de dueñas desde el primer plano (nunca hay ciclos, pero no se da por hecho).
constexpr int kMaxOwnerChain = 16;

#if JUCE_WINDOWS
class WindowsForegroundSystem final : public ForegroundSystem
{
public:
    void* foregroundWindow() const override
    {
        return GetForegroundWindow();
    }

    void* ownerOf(void* window) const override
    {
        return window != nullptr ? GetWindow(static_cast<HWND>(window), GW_OWNER) : nullptr;
    }

    bool isVisible(void* window) const override
    {
        return window != nullptr && IsWindow(static_cast<HWND>(window)) != 0 &&
               IsWindowVisible(static_cast<HWND>(window)) != 0;
    }

    bool isEnabled(void* window) const override
    {
        return window != nullptr && IsWindowEnabled(static_cast<HWND>(window)) != 0;
    }

    bool isMinimised(void* window) const override
    {
        return window != nullptr && IsIconic(static_cast<HWND>(window)) != 0;
    }

    int zIndex(void* window) const override
    {
        if (window == nullptr)
            return -1;
        int index = 0;
        for (HWND w = GetTopWindow(nullptr); w != nullptr; w = GetWindow(w, GW_HWNDNEXT), ++index)
            if (w == static_cast<HWND>(window))
                return index;
        return -1;
    }

    bool setForeground(void* window) override
    {
        // Permitido sin trucos: el proceso que llama es el de primer plano (su ventana lo tiene). Nada de
        // AttachThreadInput ni teclas simuladas.
        return window != nullptr && SetForegroundWindow(static_cast<HWND>(window)) != 0;
    }
};
#else
/// Fuera de Windows no hay primer plano que ceder (macOS: WS-042/WS-032): nunca cede.
class NullForegroundSystem final : public ForegroundSystem
{
public:
    void* foregroundWindow() const override
    {
        return nullptr;
    }
    void* ownerOf(void*) const override
    {
        return nullptr;
    }
    bool isVisible(void*) const override
    {
        return false;
    }
    bool isEnabled(void*) const override
    {
        return false;
    }
    bool isMinimised(void*) const override
    {
        return false;
    }
    int zIndex(void*) const override
    {
        return -1;
    }
    bool setForeground(void*) override
    {
        return false;
    }
};
#endif

std::atomic<bool>& handoffOption() noexcept
{
    static std::atomic<bool> enabled{true};
    return enabled;
}

std::atomic<std::uint32_t>& handoffCount() noexcept
{
    static std::atomic<std::uint32_t> count{0};
    return count;
}

std::atomic<std::uint32_t>& handoffUnconfirmedCount() noexcept
{
    static std::atomic<std::uint32_t> count{0};
    return count;
}

/// Handle como texto («0x1a2b») para el registro.
std::string handleText(void* window)
{
    char text[32] = {};
    std::snprintf(text, sizeof(text), "0x%llx",
                  static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(window)));
    return text;
}
} // namespace

std::shared_ptr<ForegroundSystem> ForegroundSystem::createNative()
{
#if JUCE_WINDOWS
    return std::make_shared<WindowsForegroundSystem>();
#else
    return std::make_shared<NullForegroundSystem>();
#endif
}

ForegroundDecision decideForegroundHandoff(const ForegroundHandoff& handoff,
                                           const std::vector<ForegroundCandidate>& others) noexcept
{
    if (!handoff.enabled || handoff.guardRefused)
        return {};
    if (!handoff.foregroundIsWindow && !handoff.foregroundIsOwned)
        return {}; // el primer plano es de otra ventana (otra aplicación o la propia app): no se toca nada
    if (handoff.hasOwner && (!handoff.ownerVisible || handoff.ownerMinimised))
        return {}; // la principal fuera de la vista (minimizada u oculta): límite declarado, que decida Windows
    const ForegroundCandidate* best = nullptr;
    for (const auto& c : others)
    {
        if (c.window == nullptr || c.zIndex < 0 || !c.visible || !c.enabled || c.minimised || c.avoid)
            continue;
        if (best == nullptr || c.zIndex < best->zIndex)
            best = &c;
    }
    if (best != nullptr) // quedan flotantes: la más alta (regla del proyecto), también sin dueña conocida (QA, H2)
        return {ForegroundTarget::Floating, best->window};
    if (handoff.ownerAllowed && handoff.hasOwner && handoff.ownerEnabled)
        return {ForegroundTarget::Owner, nullptr}; // era la última: la ventana principal de BacklineDSP
    return {}; // sin dueña conocida (clientes remotos) o en la navegación sin el editor siguiente a la vista: nada
}

ForegroundHandoff observeForegroundHandoff(const ForegroundSystem& system, void* window, bool enabled,
                                           bool guardRefused)
{
    ForegroundHandoff handoff;
    handoff.enabled = enabled;
    handoff.guardRefused = guardRefused;
    if (window == nullptr)
        return handoff;
    if (void* foreground = system.foregroundWindow(); foreground != nullptr)
    {
        handoff.foregroundIsWindow = foreground == window;
        // ¿Una ventana suya (menú o diálogo del plugin)? Se sube por la cadena de dueñas desde el primer plano. No
        // vale GetAncestor(GA_ROOTOWNER): con dueña, la raíz de la cadena es la app.
        void* step = foreground;
        for (int i = 0; !handoff.foregroundIsWindow && i < kMaxOwnerChain; ++i)
        {
            step = system.ownerOf(step);
            if (step == nullptr)
                break;
            if (step == window)
            {
                handoff.foregroundIsOwned = true;
                break;
            }
        }
    }
    if (void* owner = system.ownerOf(window); owner != nullptr)
    {
        handoff.hasOwner = true;
        handoff.ownerVisible = system.isVisible(owner);
        handoff.ownerEnabled = system.isEnabled(owner);
        handoff.ownerMinimised = system.isMinimised(owner);
    }
    return handoff;
}

//======================================================================================================================
struct JucePluginEditorHost::Impl
{
    /// Recibe los avisos de la superficie de una entrada. Vive en el montón: su dirección no cambia al mover la
    /// entrada.
    class Client final : public EditorSurfaceClient
    {
    public:
        Client(Impl& owner, PluginId plugin) : owner_(owner), plugin_(plugin)
        {
        }

        void onSurfaceAction(EditorAction action) override
        {
            owner_.postAction(plugin_, action);
        }

        void onSurfaceChanged() override
        {
            if (auto* e = owner_.findEntry(plugin_);
                e != nullptr && e->surface != nullptr && e->visibility == EditorVisibility::Visible)
            {
                owner_.notifyChanged(plugin_, *e);
                if (e->surface->contentScaleRejected()) // WS-115: deshizo la escala después de abrirse
                    owner_.postRecreate(plugin_);
            }
        }

        void onSurfaceRequest(EditorSurfaceRequest request) override
        {
            owner_.postRequest(plugin_, request);
        }

    private:
        Impl& owner_;
        PluginId plugin_;
    };

    struct Entry
    {
        std::unique_ptr<Client> client;
        std::unique_ptr<EditorSurface> surface; ///< después de `client`: se destruye antes
        std::unique_ptr<ForegroundGuard> guard = std::make_unique<ForegroundGuard>(); ///< vigila la ventana: tras ella
        EditorVisibility visibility = EditorVisibility::Closed;
        EditorPlacement placement;
        std::int64_t clientPid = 0;
        std::uint64_t hiddenStamp = 0;
        std::optional<EditorSizeReport> reportedSize; ///< WS-115: lo último avisado con onEditorSizeKnown()
        EditorPlacement request;                      ///< WS-115: lo último pedido (para recrear la ventana)
    };

    explicit Impl(PluginResolver resolverIn) : resolver(std::move(resolverIn))
    {
    }

    Entry* findEntry(PluginId plugin)
    {
        const auto it = entries.find(plugin.value);
        return it == entries.end() ? nullptr : &it->second;
    }

    const Entry* findEntry(PluginId plugin) const
    {
        const auto it = entries.find(plugin.value);
        return it == entries.end() ? nullptr : &it->second;
    }

    std::vector<EditorDisplay> currentDisplays() const
    {
        return displayProvider ? displayProvider() : desktopDisplays();
    }

    /// Pantalla destino de una petición: la pedida si existe; si no, la principal.
    static int targetDisplay(const EditorPlacement& want, const std::vector<EditorDisplay>& displays)
    {
        if (want.display >= 0 && want.display < static_cast<int>(displays.size()))
            return want.display;
        return primaryIndex(displays);
    }

    /// Posición con la que crear la ventana: elige la pantalla (y su escala) antes de crear la vista del plugin.
    std::pair<int, int> startPosition(const EditorPlacement& want) const
    {
        const auto displays = currentDisplays();
        if (displays.empty())
            return {want.x, want.y};
        const auto user = userOf(displays[static_cast<std::size_t>(targetDisplay(want, displays))]);
        return want.fullscreen ? std::pair{user.x, user.y} : std::pair{want.x, want.y};
    }

    static EditorFitOptions fitOf(const EditorPlacement& want)
    {
        return {want.fit, std::clamp(want.maxScale, kEditorMinContentScale, kEditorMaxScaleLimit)};
    }

    /// Área útil de una pantalla descontado el marco nativo de la ventana: lo más grande que puede ser su área cliente.
    static Rect usableArea(const EditorDisplay& display, const EditorFrameInsets& frame)
    {
        const auto user = userOf(display);
        return {user.x + frame.left, user.y + frame.top, user.w - frame.left - frame.right,
                user.h - frame.top - frame.bottom};
    }

    /// Coloca (y, si se pide, ajusta) la ventana según `want` (ver EditorPlacement). WS-115: con fit Auto el editor
    /// cabe en `bounds` (redimensión, escala o recorte) y `bounds` nunca pasa del área útil de la pantalla; con None,
    /// lo de WS-063; y en ningún caso una ventana mayor que el área útil de la pantalla donde queda (capToDisplay).
    void layout(Entry& entry, const EditorPlacement& want) const
    {
        entry.placement.fit = want.fit; // lo último pedido, publicado con lo aplicado
        entry.placement.maxScale = want.maxScale;
        entry.request = want;
        const auto fit = fitOf(want);
        const auto displays = currentDisplays();
        if (displays.empty())
        {
            const bool sized = want.width > 0 && want.height > 0;
            entry.surface->arrange(want.x, want.y, sized ? want.width : 0, sized ? want.height : 0, fit);
            return;
        }
        const auto& target = displays[static_cast<std::size_t>(targetDisplay(want, displays))];
        const auto user = userOf(target);
        const auto usable = usableArea(target, entry.surface->frameInsets());
        if (want.fullscreen)
        {
            auto fullFit = fit;
            if (const auto [w, h] = naturalClientSize(*entry.surface);
                fit.mode == EditorFit::None && (w > usable.w || h > usable.h))
                fullFit = {EditorFit::Auto,
                           std::min(fit.maxScale, 1.0)}; // WS-115: tope de pantalla, sin paso intermedio
            entry.surface->arrange(usable.x, usable.y, usable.w, usable.h, fullFit);
            capToDisplay(entry, fit);
            return;
        }
        const bool sized = want.width > 0 && want.height > 0;
        const auto current = entry.surface->placement();
        Rect area{want.x, want.y, sized ? want.width : current.width, sized ? want.height : current.height};
        const bool displayExists = want.display >= 0 && want.display < static_cast<int>(displays.size());
        if (!displayExists)
        {
            // La pantalla pedida no existe (p. ej. un monitor desconectado): la ventana se lleva al área útil de la
            // principal. Con una pantalla que existe se respetan las coordenadas tal cual, aunque caigan fuera.
            area.x = std::clamp(area.x, user.x, user.x + std::max(0, user.w - area.w));
            area.y = std::clamp(area.y, user.y, user.y + std::max(0, user.h - area.h));
        }
        // WS-115: un editor que a su tamaño propio no cabría en la pantalla se ajusta directamente a su área útil (sin
        // pasar por una ventana mayor que la pantalla).
        const auto [naturalWidth, naturalHeight] = naturalClientSize(*entry.surface);
        const bool ownSize = !sized || (want.fit == EditorFit::None && !entry.surface->info().resizable);
        if (ownSize && usable.w > 0 && usable.h > 0 && (naturalWidth > usable.w || naturalHeight > usable.h))
        {
            entry.surface->arrange(usable.x, usable.y, usable.w, usable.h,
                                   {EditorFit::Auto, std::min(fit.maxScale, 1.0)});
            return;
        }
        if (sized)
        {
            if (want.fit == EditorFit::Auto) // WS-115: el área nunca pasa del área útil de la pantalla
            {
                area.w = std::min(area.w, std::max(1, usable.w));
                area.h = std::min(area.h, std::max(1, usable.h));
            }
            entry.surface->arrange(area.x, area.y, area.w, area.h, fit);
        }
        else
            entry.surface->arrange(area.x, area.y, 0, 0, fit); // su tamaño propio, a escala natural
        capToDisplay(entry, fit);
    }

    /// WS-115: área cliente que tendría la ventana con el editor a su tamaño propio (escala 1, sin recorte).
    static std::pair<int, int> naturalClientSize(const EditorSurface& surface)
    {
        const auto info = surface.info();
        const auto natural = surface.editorSize().size;
        const int bar = surface.hostBarHeight();
        const bool own = !info.resizable && natural.width > 0 && natural.height > 0;
        const int width = own ? natural.width : static_cast<int>(info.contentWidth / std::max(info.contentScale, 0.01));
        const int height =
            own ? natural.height : static_cast<int>(info.contentHeight / std::max(info.contentScale, 0.01));
        return {std::max(width, bar > 0 ? kEditorMinWindowWidth : 1), height + bar};
    }

    /// WS-115: nunca una ventana mayor que el área útil de la pantalla donde queda. Si lo es (EditorFit::None, o un
    /// editor con su tamaño propio), se ajusta con Auto a esa área (sin ampliar) y queda dentro de ella.
    void capToDisplay(Entry& entry, const EditorFitOptions& fit) const
    {
        const auto displays = currentDisplays();
        if (displays.empty())
            return;
        const auto now = entry.surface->placement();
        const int index = displayIndexFor({now.x, now.y, now.width, now.height}, displays);
        const auto usable = usableArea(displays[static_cast<std::size_t>(index)], entry.surface->frameInsets());
        if (usable.w <= 0 || usable.h <= 0 || (now.width <= usable.w && now.height <= usable.h))
            return;
        entry.surface->arrange(usable.x, usable.y, usable.w, usable.h, {EditorFit::Auto, std::min(fit.maxScale, 1.0)});
    }

    /// Actualiza entry.placement con lo realmente aplicado: posición y tamaño de la ventana, pantalla donde está y si
    /// cubre el área útil de ésta.
    void refreshPlacement(Entry& entry) const
    {
        if (entry.surface == nullptr)
            return;
        const auto now = entry.surface->placement();
        entry.placement.x = now.x;
        entry.placement.y = now.y;
        entry.placement.width = now.width;
        entry.placement.height = now.height;
        entry.placement.frame = entry.surface->frame(); // WS-086 (b): el marco real, no el pedido
        entry.placement.scale = now.scale;              // WS-115
        entry.placement.clipped = now.clipped;
        entry.placement.fitBy = now.fitBy;
        entry.placement.owner = now.owner;   // WS-123
        entry.placement.window = now.window; // WS-134
        const auto displays = currentDisplays();
        entry.placement.display = 0;
        entry.placement.fullscreen = false;
        if (displays.empty())
            return;
        const int index = displayIndexFor({now.x, now.y, now.width, now.height}, displays);
        entry.placement.display = index;
        const auto frame = entry.surface->frameInsets();
        const auto user = userOf(displays[static_cast<std::size_t>(index)]);
        const Rect area{user.x + frame.left, user.y + frame.top, user.w - frame.left - frame.right,
                        user.h - frame.top - frame.bottom};
        entry.placement.fullscreen =
            now.x >= area.x - 1 && now.y >= area.y - 1 && now.x + now.width <= area.x + area.w + 1 &&
            now.y + now.height <= area.y + area.h + 1 && now.width >= area.w - kFullscreenTolerance &&
            now.height >= area.h - kFullscreenTolerance;
    }

    void notifyChanged(PluginId plugin, Entry& entry)
    {
        refreshPlacement(entry);
        reportSize(plugin, entry);
        if (listener != nullptr)
            listener->onEditorChanged(plugin, entry.visibility, entry.placement);
    }

    /// WS-115: avisa del tamaño natural y los límites del editor si cambiaron desde el último aviso.
    void reportSize(PluginId plugin, Entry& entry)
    {
        if (entry.surface == nullptr)
            return;
        const auto report = entry.surface->editorSize();
        if (report.size.width <= 0 || report.size.height <= 0)
            return; // GUI flotante de CLAP: el host no la dimensiona
        if (entry.reportedSize && entry.reportedSize->size == report.size &&
            entry.reportedSize->scalableKnown == report.scalableKnown)
            return;
        entry.reportedSize = report;
        if (listener != nullptr)
            listener->onEditorSizeKnown(plugin, report.size, report.scalableKnown);
    }

    /// Las acciones se entregan en un mensaje posterior: el listener puede cerrar la ventana cuyo botón se pulsó.
    void postAction(PluginId plugin, EditorAction action)
    {
        juce::MessageManager::callAsync(
            [weak = std::weak_ptr<int>(alive), this, plugin, action]
            {
                if (weak.expired())
                    return;
                if (listener != nullptr)
                    listener->onEditorAction(plugin, action);
                if (action == EditorAction::Close && findEntry(plugin) != nullptr)
                    close(plugin);
            });
    }

    /// Lo que pide el plugin sobre su ventana, también en un mensaje posterior: cerrar destruye la superficie que
    /// avisa. Mostrar a petición del plugin nunca pide el primer plano.
    void postRequest(PluginId plugin, EditorSurfaceRequest request)
    {
        juce::MessageManager::callAsync(
            [weak = std::weak_ptr<int>(alive), this, plugin, request]
            {
                if (weak.expired() || findEntry(plugin) == nullptr)
                    return;
                switch (request)
                {
                case EditorSurfaceRequest::Show:
                    show(plugin, EditorFocus{false, 0});
                    break;
                case EditorSurfaceRequest::Hide:
                    hide(plugin);
                    break;
                case EditorSurfaceRequest::Close:
                    close(plugin);
                    break;
                }
            });
    }

    /// WS-183: cómo se va la ventana.
    enum class Departure : std::uint8_t
    {
        /// Se destruye (la X, «Cerrar», editor.close, la petición del plugin, el cierre del plugin o de la sesión, la
        /// recreación): a la otra flotante visible más alta o, si era la última, a la principal.
        Close,
        /// Se oculta (editor.hide: el ocultado por tapar PÁNICO, WS-179; la petición del plugin): las demás flotantes
        /// no son candidatas, porque el motor no sabe cuáles están sobre los controles de directo ni cuáles se ocultan
        /// en la misma pasada, y lo que importa es que PÁNICO y su atajo queden accesibles: a la principal.
        Hide,
        /// Se oculta al pasar con Anterior/Siguiente al editor que se acaba de abrir (QA, H1): sólo a ese editor, nunca
        /// a la principal.
        Navigate
    };

    /// WS-183: justo antes de destruir u ocultar la ventana de `entry` (la de `plugin`), con la ventana aún viva. Vale
    /// para todas las vías: la X del marco y «Cerrar» de la barra de host (onSurfaceAction(Close) -> postAction ->
    /// close), editor.close, editor.hide (también el de PÁNICO), la petición del plugin, el cierre del plugin o de la
    /// sesión y la recreación por escala. Si el primer plano es esa ventana (o una suya), lo cede según
    /// decideForegroundHandoff: a la otra flotante visible más alta o, si era la última, a la dueña; si es de otra
    /// aplicación, no toca nada. Antes, la guarda de la apertura sin foco (WS-012): si la ventana se quedó con el
    /// primer plano sin un clic, lo devuelve a quien lo tenía y no se cede. El guardián del proceso (WS-125) no se
    /// consulta: su veredicto es del instante (sin entrada reciente «actuaría» también con un primer plano legítimo) y
    /// ya devolvió en su momento lo que se tomó sin gesto. Tras ceder a la dueña ve una ventana ajena y no hace nada;
    /// para ceder a otra flotante (ventana del motor) se le abre la ventana de petición del cliente, como con
    /// bringToFront. En Navigate la única candidata es `navigateTo` y nunca la principal (QA, H1). Tras ceder se
    /// comprueba que el primer plano cambió de verdad; si no, se anota sin reintentar (QA, H5). Devuelve el destino
    /// aplicado y confirmado.
    ForegroundTarget handOffForeground(PluginId plugin, Entry& entry, Departure departure,
                                       std::optional<PluginId> navigateTo = std::nullopt)
    {
        if (entry.surface == nullptr || foregroundSystem == nullptr)
            return ForegroundTarget::None;
        void* window = entry.surface->nativeWindowHandle();
        if (window == nullptr)
            return ForegroundTarget::None;
        const bool guardRefused = entry.guard != nullptr && entry.guard->refuse();
        auto observed = observeForegroundHandoff(*foregroundSystem, window,
                                                 JucePluginEditorHost::foregroundHandoffEnabled(), guardRefused);
        observed.ownerAllowed = departure != Departure::Navigate;
        std::vector<ForegroundCandidate> others;
        if (observed.foregroundIsWindow || observed.foregroundIsOwned)
            for (const auto& [id, other] : entries)
            {
                if (id == plugin.value || other.surface == nullptr || other.visibility != EditorVisibility::Visible)
                    continue;
                if (departure == Departure::Navigate)
                {
                    if (!navigateTo || id != navigateTo->value)
                        continue; // sólo el editor al que se pasa
                }
                else if (other.surface->frame() != EditorFrame::Native)
                    continue; // sólo las otras flotantes; la del hueco es parte de la ventana principal
                void* handle = other.surface->nativeWindowHandle();
                if (handle == nullptr)
                    continue;
                ForegroundCandidate candidate;
                candidate.window = handle;
                candidate.zIndex = foregroundSystem->zIndex(handle);
                candidate.visible = foregroundSystem->isVisible(handle);
                candidate.enabled = foregroundSystem->isEnabled(handle);
                candidate.minimised = foregroundSystem->isMinimised(handle);
                candidate.avoid = departure == Departure::Hide;
                others.push_back(candidate);
            }
        const auto decision = decideForegroundHandoff(observed, others);
        void* target = nullptr;
        switch (decision.target)
        {
        case ForegroundTarget::None:
            return ForegroundTarget::None;
        case ForegroundTarget::Floating:
            // Ventana del motor: sin esto, el guardián la tomaría por una activación sin gesto (cierre por el remoto o
            // MIDI, sin entrada reciente) y devolvería el primer plano a la última ventana ajena. La guarda de esa
            // flotante (WS-012), si sigue armada, tampoco debe devolverlo.
            ForegroundKeeper::allowFor(static_cast<int>(kForegroundClientAskMs));
            for (auto& item : entries)
                if (item.second.surface != nullptr && item.second.guard != nullptr &&
                    item.second.surface->nativeWindowHandle() == decision.window)
                    item.second.guard->disarm();
            target = decision.window;
            break;
        case ForegroundTarget::Owner:
            target = foregroundSystem->ownerOf(window);
            break;
        }
        // QA (H5): una sola petición; después se comprueba que el primer plano está en el destino. Si no (el sistema la
        // rechazó o la activación quedó pendiente en otro hilo), se anota y no se reintenta: nada de AttachThreadInput,
        // teclas simuladas ni AllowSetForegroundWindow a terceros.
        const bool accepted = foregroundSystem->setForeground(target);
        void* now = foregroundSystem->foregroundWindow();
        if (!accepted || now != target)
        {
            ++handoffUnconfirmedCount();
            ForegroundKeeper::appendLog(
                "Cesión del primer plano no confirmada: no pasó de la ventana del editor " + handleText(window) +
                " a " + handleText(target) +
                (decision.target == ForegroundTarget::Owner ? " (la principal)" : " (flotante)") +
                (accepted ? "; el sistema aceptó la petición, pero sigue en " + handleText(now)
                          : "; el sistema rechazó la petición") +
                "; no se reintenta");
            return ForegroundTarget::None;
        }
        ++handoffCount();
        return decision.target;
    }

    static void returnForeground(std::int64_t clientPid)
    {
#if JUCE_WINDOWS
        if (clientPid > 0)
            AllowSetForegroundWindow(static_cast<DWORD>(clientPid));
#else
        (void)clientPid;
#endif
    }

    /// Muestra una ventana ya creada. La guarda de primer plano ya está armada (o desarmada) por el llamante.
    EditorShowResult showEntry(PluginId plugin, Entry& entry, const EditorFocus& focus)
    {
        if (focus.clientPid != 0)
            entry.clientPid = focus.clientPid;
        entry.surface->setVisible(true, focus.bringToFront);
        entry.visibility = EditorVisibility::Visible;
        entry.hiddenStamp = 0;
        if (!focus.bringToFront)
            entry.guard->refuse(); // activaciones al mostrar o al montar la vista del plugin
        const bool foreground = entry.surface->applyFocus(focus.bringToFront);
        notifyChanged(plugin, entry);
        return {true, foreground};
    }

    /// WS-086 (b): última oportunidad de capturar la miniatura, con la ventana aún visible. Nunca con la ventana
    /// oculta.
    void beforeHide(PluginId plugin, const Entry& entry) const
    {
        if (beforeHideHook && entry.surface != nullptr && entry.visibility == EditorVisibility::Visible)
            beforeHideHook(plugin);
    }

    static void prepareGuard(Entry& entry, const EditorFocus& focus)
    {
        ForegroundKeeper::ensureHooks(); // WS-125
        if (focus.bringToFront)
        {
            ForegroundKeeper::allowFor(static_cast<int>(kForegroundClientAskMs)); // WS-125: activación del cliente
            entry.guard->disarm();
        }
        else
            entry.guard->arm(); // antes de crear o mostrar: recuerda quién tiene el primer plano
    }

    EditorShowResult open(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus)
    {
        ForegroundKeeper::CreationScope creating(!focus.bringToFront); // WS-133: ventanas nuevas sin activación
        auto* instance = asHostedPluginInstance(resolver ? resolver(plugin) : nullptr);
        if (instance == nullptr || !hasEditorNoThrow(*instance))
            return {};

        auto& entry = entries[plugin.value];
        prepareGuard(entry, focus);
        if (entry.surface == nullptr)
        {
            entry.client = std::make_unique<Client>(*this, plugin);
            EditorSurfaceOptions options;
            options.title = instance->description().ref.name;
            options.frame = placement.frame;                                // WS-086 (b): sólo al crear la ventana
            options.contentScale = noContentScale.count(plugin.value) == 0; // WS-115
            options.ownerWindow = focus.ownerWindow;                        // WS-123: antes de mostrarla
            std::tie(options.x, options.y) = startPosition(placement);
            std::string error;
            try // WS-264 (a): una excepción del plugin al crear su editor es el fallo de abrir editor de siempre
            {
                entry.surface = instance->createEditorSurface(options, *entry.client, error);
            }
            catch (const std::exception& thrown)
            {
                entry.surface.reset();
                error = thrown.what();
            }
            catch (...)
            {
                entry.surface.reset();
                error = "excepción desconocida";
            }
            if (entry.surface == nullptr)
            {
                entries.erase(plugin.value);
                return {};
            }
            entry.guard->watch(entry.surface->nativeWindowHandle());
            if (!focus.bringToFront)
                entry.guard->refuse(); // activaciones al crear la ventana o al reparentar la vista del plugin
            reportSize(plugin, entry); // WS-115: el tamaño natural, antes de ajustarlo al área
        }
        else
            adoptOwner(entry, focus); // WS-123: ya creada; sólo si está oculta
        layout(entry, placement);
        const auto shown = showEntry(plugin, entry, focus);
        return recreateIfScaleRejected(plugin, placement, focus, shown);
    }

    /// WS-115: la reversión llega en un aviso de la propia superficie: se recrea en un mensaje posterior, sin foco.
    void postRecreate(PluginId plugin)
    {
        juce::MessageManager::callAsync(
            [weak = std::weak_ptr<int>(alive), this, plugin]
            {
                if (weak.expired())
                    return;
                auto* entry = findEntry(plugin);
                if (entry == nullptr || entry->surface == nullptr || entry->visibility != EditorVisibility::Visible)
                    return;
                prepareGuard(*entry, EditorFocus{false, entry->clientPid});
                recreateIfScaleRejected(plugin, entry->request, EditorFocus{false, entry->clientPid}, {true, false});
            });
    }

    /// WS-115: el plugin rechazó la escala de contenido con su vista ya incrustada. Algunos (UA) escalan su vista
    /// interna sin cambiar el tamaño que dicen y no la deshacen: la ventana se destruye y se vuelve a crear sin escala
    /// (con el mismo marco), así que queda a su tamaño natural recortada. Una vez por instancia.
    EditorShowResult recreateIfScaleRejected(PluginId plugin, const EditorPlacement& placement,
                                             const EditorFocus& focus, EditorShowResult shown)
    {
        auto* entry = findEntry(plugin);
        if (entry == nullptr || entry->surface == nullptr || !entry->surface->contentScaleRejected() ||
            !noContentScale.insert(plugin.value).second)
            return shown;
        ++scaleRecreations[plugin.value];
        if (const auto before = entry->surface->info(); true) // WS-126: por qué, con la traza de la que se destruye
            recreationNotes[plugin.value] =
                std::string(
                    before.lateFitCorrections > 0
                        ? "la vigilancia del ajuste vio el editor fuera del área o una vista nativa mayor que el "
                          "cuerpo"
                        : "el plugin rechazó o deshizo la escala") +
                "; traza: " + before.scaleTrace;
        auto again = placement;
        again.frame = entry->surface->frame();
        auto focusAgain = focus; // WS-123: la ventana nueva conserva el dueño de la anterior
        if (const auto owner = entry->surface->ownerWindow(); owner != 0)
            focusAgain.ownerWindow = owner;
        handOffForeground(plugin, *entry, Departure::Close); // WS-183: se destruye; la nueva se abre sin activación
        entry = findEntry(plugin); // ceder envía WM_ACTIVATE a la ventana: no se da nada por hecho
        if (entry == nullptr || entry->surface == nullptr)
            return shown;
        entry->guard->disarm();
        entry->surface.reset();      // destruye el editor del plugin y la ventana (sin aviso Closed: se recrea ya)
        entry->placement.window = 0; // WS-134: la anterior ya no existe; open() publica la nueva
        entry->client.reset();
        entry->visibility = EditorVisibility::Closed;
        entry->reportedSize.reset();
        return open(plugin, again, focusAgain);
    }

    /// WS-123: dueño pedido para una ventana ya creada. Sólo se aplica si está oculta (con la ventana visible no se
    /// cambia: el cliente la cierra y la vuelve a abrir); 0 = sin petición, se conserva el que tenga.
    static void adoptOwner(Entry& entry, const EditorFocus& focus)
    {
        if (focus.ownerWindow == 0 || entry.surface == nullptr || entry.visibility == EditorVisibility::Visible ||
            entry.surface->ownerWindow() == focus.ownerWindow)
            return;
        entry.surface->setOwnerWindow(focus.ownerWindow);
    }

    EditorShowResult showAt(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus)
    {
        ForegroundKeeper::CreationScope creating(!focus.bringToFront); // WS-133
        auto* entry = findEntry(plugin);
        if (entry == nullptr || entry->surface == nullptr)
            return {};
        prepareGuard(*entry, focus);
        adoptOwner(*entry, focus); // WS-123
        layout(*entry, placement);
        const auto shown = showEntry(plugin, *entry, focus);
        return recreateIfScaleRejected(plugin, placement, focus, shown); // WS-115
    }

    EditorShowResult show(PluginId plugin, const EditorFocus& focus)
    {
        ForegroundKeeper::CreationScope creating(!focus.bringToFront); // WS-133
        auto* entry = findEntry(plugin);
        if (entry == nullptr || entry->surface == nullptr)
            return {};
        prepareGuard(*entry, focus);
        adoptOwner(*entry, focus); // WS-123
        return showEntry(plugin, *entry, focus);
    }

    /// `navigateTo`: Anterior/Siguiente (WS-183, QA H1), el editor al que se pasa, ya abierto o mostrado.
    void hide(PluginId plugin, std::optional<PluginId> navigateTo = std::nullopt)
    {
        auto* entry = findEntry(plugin);
        if (entry == nullptr || entry->visibility != EditorVisibility::Visible)
            return;
        beforeHide(plugin, *entry);
        // WS-183: antes de ocultarla. editor.hide (también el de tapar PÁNICO, WS-179): a la principal; navegación: al
        // editor siguiente, nunca a la principal.
        handOffForeground(plugin, *entry, navigateTo ? Departure::Navigate : Departure::Hide, navigateTo);
        entry = findEntry(plugin); // ceder envía WM_ACTIVATE a la ventana: no se da nada por hecho
        if (entry == nullptr || entry->surface == nullptr || entry->visibility != EditorVisibility::Visible)
            return;
        entry->guard->disarm();
        entry->surface->setVisible(false, false);
        entry->visibility = EditorVisibility::Hidden;
        entry->hiddenStamp = ++hideCounter;
        ForegroundKeeper::reclaim(); // WS-125: ocultar la activa hace que Windows active otra ventana nuestra
        returnForeground(entry->clientPid);
        notifyChanged(plugin, *entry);

        // Como mucho kMaxHiddenEditors ocultos, de cualquier formato: un editor oculto retiene su memoria (SPIKE-ipc,
        // ~60 MB en TDR Nova).
        for (;;)
        {
            int hidden = 0;
            std::uint32_t oldest = 0;
            std::uint64_t oldestStamp = std::numeric_limits<std::uint64_t>::max();
            for (const auto& [id, e] : entries)
                if (e.visibility == EditorVisibility::Hidden)
                {
                    ++hidden;
                    if (e.hiddenStamp < oldestStamp)
                    {
                        oldestStamp = e.hiddenStamp;
                        oldest = id;
                    }
                }
            if (hidden <= kMaxHiddenEditors)
                break;
            close(PluginId{oldest});
        }
    }

    void close(PluginId plugin)
    {
        auto it = entries.find(plugin.value);
        if (it == entries.end())
            return;
        beforeHide(plugin, it->second);
        it = entries.find(plugin.value); // el gancho no cierra ni abre editores, pero no se da por hecho
        if (it == entries.end())
            return;
        // WS-183: la X del marco y «Cerrar» de la barra de host llegan aquí (postAction), igual que editor.close, la
        // petición del plugin y el cierre del plugin o de la sesión: el primer plano, antes de destruir, a la otra
        // flotante más alta o, si era la última, a la principal.
        handOffForeground(plugin, it->second, Departure::Close);
        it = entries.find(plugin.value); // ceder envía WM_ACTIVATE a la ventana: no se da nada por hecho
        if (it == entries.end())
            return;
        auto entry = std::move(it->second);
        entries.erase(it);
        // Destruir, no ocultar: la superficie destruye el editor del plugin (que libera su vista) y después la ventana.
        entry.guard.reset(); // vigila la ventana: primero
        entry.surface.reset();
        entry.placement.window = 0; // WS-134
        entry.visibility = EditorVisibility::Closed;
        ForegroundKeeper::reclaim(); // WS-125: destruir la activa hace que Windows active otra ventana nuestra
        returnForeground(entry.clientPid);
        if (listener != nullptr)
            listener->onEditorChanged(plugin, EditorVisibility::Closed, entry.placement);
    }

    void closeAll()
    {
        while (!entries.empty())
            close(PluginId{entries.begin()->first});
    }

    EditorResizeResult resize(PluginId plugin, int width, int height)
    {
        auto* entry = findEntry(plugin);
        if (entry == nullptr || entry->surface == nullptr || width <= 0 || height <= 0)
            return {};
        const auto result = entry->surface->resizeContent(width, height);
        if (result.ok)
            notifyChanged(plugin, *entry);
        return result;
    }

    PluginResolver resolver;
    DisplayProvider displayProvider;              ///< vacío = las pantallas de JUCE
    std::function<void(PluginId)> beforeHideHook; ///< WS-086 (b)
    EditorListener* listener = nullptr;
    std::map<std::uint32_t, Entry> entries;
    std::set<std::uint32_t> noContentScale;                  ///< WS-115: plugins sin escala de contenido
    std::map<std::uint32_t, std::uint32_t> scaleRecreations; ///< WS-115: diagnóstico
    std::map<std::uint32_t, std::string> recreationNotes;    ///< WS-126: diagnóstico
    std::uint64_t hideCounter = 0;
    std::shared_ptr<ForegroundSystem> foregroundSystem =
        ForegroundSystem::createNative();                  ///< WS-183 (doble en los tests)
    std::shared_ptr<int> alive = std::make_shared<int>(0); ///< los mensajes pendientes comprueban que el host vive
};

//======================================================================================================================
JucePluginEditorHost::JucePluginEditorHost(PluginResolver resolver) : impl_(std::make_unique<Impl>(std::move(resolver)))
{
    ForegroundKeeper::acquire(); // WS-125
}

JucePluginEditorHost::~JucePluginEditorHost()
{
    impl_->listener = nullptr;
    impl_->closeAll();
    ForegroundKeeper::release(); // WS-125
}

void JucePluginEditorHost::setForegroundKeeper(bool prevent, bool giveBack)
{
    ForegroundKeeper::setLayers(prevent, giveBack);
}

bool JucePluginEditorHost::foregroundHooksInstalled()
{
    return ForegroundKeeper::hooksInstalled();
}

// WS-133: interruptores de diagnóstico y tests del guardián. Sin declaración en JucePluginEditorHost.h (cabecera
// compartida): los tests que los usan los declaran. Con `noActivateWhileCreating`, las ventanas de nivel superior que
// nacen en el hilo de mensajes mientras se crea o se muestra un editor sin petición de foco llevan WS_EX_NOACTIVATE
// hasta el final (activo por defecto); con `returnFromHelperThread`, la devolución del primer plano corre en un hilo
// auxiliar (apagado por defecto: con main bloqueado no devuelve desde un hilo que no es el del primer plano).
// @thread main @owner sin transferencia @blocking no (para y arranca el hilo auxiliar)
void setForegroundKeeperExperimentForTests(bool noActivateWhileCreating, bool returnFromHelperThread)
{
    ForegroundKeeper::setExperiment(noActivateWhileCreating, returnFromHelperThread);
}

/// WS-133: ventanas creadas sin activación por el ámbito de creación (diagnóstico). @thread main @owner valor
/// @blocking no
std::uint32_t foregroundWindowsCreatedWithoutActivationForTests()
{
    return ForegroundKeeper::markedNoActivate();
}

std::uint32_t JucePluginEditorHost::foregroundActivationsRefused()
{
    return ForegroundKeeper::prevented();
}

std::uint32_t JucePluginEditorHost::foregroundReturns()
{
    return ForegroundKeeper::returned();
}

bool JucePluginEditorHost::foregroundPreventionEnabled()
{
    return ForegroundKeeper::preventionEnabled();
}

bool JucePluginEditorHost::foregroundReturnEnabled()
{
    return ForegroundKeeper::returnEnabled();
}

std::vector<std::string> JucePluginEditorHost::takeForegroundLog()
{
    return ForegroundKeeper::takeLog();
}

void JucePluginEditorHost::appendForegroundLog(std::string line)
{
    ForegroundKeeper::appendLog(std::move(line));
}

void JucePluginEditorHost::setForegroundSystem(std::shared_ptr<ForegroundSystem> system)
{
    impl_->foregroundSystem = system != nullptr ? std::move(system) : ForegroundSystem::createNative();
}

bool JucePluginEditorHost::setForegroundHandoffEnabled(bool enabled)
{
    return handoffOption().exchange(enabled);
}

bool JucePluginEditorHost::foregroundHandoffEnabled()
{
    return handoffOption().load() && getAppEnv("BACKLINEDSP_NO_FOREGROUND_HANDOFF") != "1";
}

std::uint32_t JucePluginEditorHost::foregroundHandoffs()
{
    return handoffCount().load();
}

std::uint32_t JucePluginEditorHost::foregroundHandoffsUnconfirmed()
{
    return handoffUnconfirmedCount().load();
}

EditorShowResult JucePluginEditorHost::open(PluginId plugin, const EditorPlacement& placement, const EditorFocus& focus)
{
    return impl_->open(plugin, placement, focus);
}

EditorShowResult JucePluginEditorHost::show(PluginId plugin, const EditorFocus& focus)
{
    return impl_->show(plugin, focus);
}

EditorShowResult JucePluginEditorHost::showAt(PluginId plugin, const EditorPlacement& placement,
                                              const EditorFocus& focus)
{
    return impl_->showAt(plugin, placement, focus);
}

void JucePluginEditorHost::setDisplayProvider(DisplayProvider provider)
{
    impl_->displayProvider = std::move(provider);
}

void JucePluginEditorHost::setBeforeHideHook(std::function<void(PluginId)> hook)
{
    impl_->beforeHideHook = std::move(hook);
}

std::optional<EditorFrame> JucePluginEditorHost::frame(PluginId plugin) const
{
    const auto* entry = impl_->findEntry(plugin);
    if (entry == nullptr || entry->surface == nullptr)
        return std::nullopt;
    return entry->surface->frame();
}

int JucePluginEditorHost::hostBarHeight(PluginId plugin) const
{
    const auto* entry = impl_->findEntry(plugin);
    if (entry == nullptr || entry->surface == nullptr)
        return 0;
    return entry->surface->hostBarHeight();
}

void JucePluginEditorHost::hide(PluginId plugin)
{
    impl_->hide(plugin);
}

void JucePluginEditorHost::hideForNavigation(PluginId from, PluginId to)
{
    impl_->hide(from, to);
}

void JucePluginEditorHost::close(PluginId plugin)
{
    impl_->close(plugin);
}

void JucePluginEditorHost::closeAll()
{
    impl_->closeAll();
}

EditorVisibility JucePluginEditorHost::visibility(PluginId plugin) const
{
    const auto* entry = impl_->findEntry(plugin);
    return entry == nullptr ? EditorVisibility::Closed : entry->visibility;
}

void JucePluginEditorHost::setListener(EditorListener* listener)
{
    impl_->listener = listener;
}

void* JucePluginEditorHost::nativeWindowHandle(PluginId plugin) const
{
    const auto* entry = impl_->findEntry(plugin);
    if (entry == nullptr || entry->surface == nullptr)
        return nullptr;
    return entry->surface->nativeWindowHandle();
}

std::size_t JucePluginEditorHost::openWindowCount() const
{
    return impl_->entries.size();
}

std::uint32_t JucePluginEditorHost::refusedActivations(PluginId plugin) const
{
    const auto* entry = impl_->findEntry(plugin);
    if (entry == nullptr || entry->guard == nullptr)
        return 0;
    return entry->guard->refusedCount();
}

EditorResizeResult JucePluginEditorHost::resize(PluginId plugin, int width, int height)
{
    return impl_->resize(plugin, width, height);
}

std::optional<EditorSurfaceInfo> JucePluginEditorHost::surfaceInfo(PluginId plugin) const
{
    const auto* entry = impl_->findEntry(plugin);
    if (entry == nullptr || entry->surface == nullptr)
        return std::nullopt;
    return entry->surface->info();
}

std::optional<EditorFrameInsets> JucePluginEditorHost::frameInsets(PluginId plugin) const
{
    const auto* entry = impl_->findEntry(plugin);
    if (entry == nullptr || entry->surface == nullptr)
        return std::nullopt;
    return entry->surface->frameInsets();
}

void JucePluginEditorHost::setContentScaleAllowed(PluginId plugin, bool allowed)
{
    if (allowed)
        impl_->noContentScale.erase(plugin.value);
    else
        impl_->noContentScale.insert(plugin.value);
}

std::string JucePluginEditorHost::recreationNote(PluginId plugin) const
{
    const auto it = impl_->recreationNotes.find(plugin.value);
    return it == impl_->recreationNotes.end() ? std::string() : it->second;
}

std::uint32_t JucePluginEditorHost::contentScaleRecreations(PluginId plugin) const
{
    const auto it = impl_->scaleRecreations.find(plugin.value);
    return it == impl_->scaleRecreations.end() ? 0 : it->second;
}

void* JucePluginEditorHost::pluginParentHandle(PluginId plugin) const
{
    const auto* entry = impl_->findEntry(plugin);
    if (entry == nullptr || entry->surface == nullptr)
        return nullptr;
    return entry->surface->pluginParentHandle();
}
} // namespace backlinedsp::plugins_detail
