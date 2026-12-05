// WS-123 (parte UI): el editor como ventana owned de la app contra el motor real en proceso (audio simulado, plugin de
// prueba con editor) y la mitigación «soltar y recuperar» con un plugin lento. La «app» es una ventana propia en su
// PROPIO hilo con su bucle de mensajes (como la app real, que vive en otro proceso: para el SO, una relación
// dueña/owned entre hilos distintos une sus colas de entrada igual que entre procesos); el hilo del test hace de main
// del motor y de hilo de mensajes del editor.
//
// Seguridad (regla del proyecto): ninguna ventana toca el escritorio real (el editor y la «app» nacen en la pantalla
// virtual de WS-068, aserción previa de bounds), sólo se abre tras comprobar por pid el primer plano y la inactividad
// del usuario ANTES de cada apertura (WindowTestGate.h, entre 3 s y 180 s: hallazgo WS-125, con más de 200 s Windows
// deja robar el primer plano), sin primer plano pedido, sin entrada simulada y sin activar ninguna ventana (orden Z con
// SWP_NOACTIVATE). Si no se puede, SKIP con el motivo y la inactividad medida. Sólo Windows. Nombres ASCII.

#include "Ws032bSupport.h"
#include "backlinedsp/ui/EditorOwnership.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

#if defined(_WIN32)

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;
using json = nlohmann::json;

namespace
{
using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point from)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
}

std::uint64_t valueOf(HWND window)
{
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(window));
}

HWND handleOf(std::uint64_t value)
{
    return reinterpret_cast<HWND>(static_cast<std::uintptr_t>(value));
}

/// Rectángulo físico de un rectángulo lógico de JUCE.
RECT physicalOf(juce::Rectangle<int> logical)
{
    const auto physical = juce::Desktop::getInstance().getDisplays().logicalToPhysical(logical);
    return RECT{physical.getX(), physical.getY(), physical.getRight(), physical.getBottom()};
}

bool outsideRealDesktop(const RECT& rect)
{
    return MonitorFromRect(&rect, MONITOR_DEFAULTTONULL) == nullptr;
}

/// ¿Está `upper` por encima de `lower` en el orden Z?
bool isAbove(HWND upper, HWND lower)
{
    for (HWND w = GetWindow(upper, GW_HWNDNEXT); w != nullptr; w = GetWindow(w, GW_HWNDNEXT))
        if (w == lower)
            return true;
    return false;
}

/// Pone `window` (sin activarla) justo por encima de `target`; es la parte de orden Z de «activar» una ventana. Desde
/// un proceso sin el primer plano, HWND_TOP no hace nada si tuviera que pasar por encima de la ventana de otra
/// aplicación; colocarla justo encima de otra propia sí funciona.
void placeJustAbove(HWND window, HWND target)
{
    if (isAbove(window, target))
        return;
    HWND insertAfter = GetWindow(target, GW_HWNDPREV);
    while (insertAfter == window)
        insertAfter = GetWindow(insertAfter, GW_HWNDPREV);
    SetWindowPos(window, insertAfter != nullptr ? insertAfter : HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

/// Inactividad del usuario y primer plano antes de abrir nada: el motivo para no abrir, o vacío. Anota la inactividad.
std::string openBlocker(double* idleOut = nullptr)
{
    if (auto blocker = test::windowTestBlocker(); !blocker.empty())
        return blocker;
    const double idle = test::userIdleSeconds();
    if (idleOut != nullptr)
        *idleOut = idle;
    return {};
}

/// La «app» de prueba: dos ventanas de nivel superior (la «app» y «otra aplicación») en su propio hilo con su bucle de
/// mensajes. Nunca toma el primer plano.
class AppThread
{
public:
    explicit AppThread(RECT appBounds, RECT otherBounds) : appBounds_(appBounds), otherBounds_(otherBounds)
    {
        thread_ = std::thread([this] { threadMain(); });
        std::unique_lock<std::mutex> lock(mutex_);
        started_.wait(lock, [this] { return ready_; });
    }
    ~AppThread()
    {
        close();
    }
    AppThread(const AppThread&) = delete;
    AppThread& operator=(const AppThread&) = delete;

    HWND app() const noexcept
    {
        return app_;
    }
    HWND other() const noexcept
    {
        return other_;
    }

    /// Ejecuta `task` en el hilo de las ventanas y devuelve cuánto tardó en ese hilo (ms). No espera: el resultado se
    /// lee con `lastMs()` cuando `done()` sea true. El hilo del test sigue bombeando el motor mientras tanto.
    void post(std::function<void()> task)
    {
        done_ = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            job_ = std::move(task);
        }
        PostThreadMessageW(threadId_, kRunMessage, 0, 0);
    }
    bool done() const noexcept
    {
        return done_.load();
    }
    double lastMs() const noexcept
    {
        return lastMs_.load();
    }

    void close()
    {
        if (!thread_.joinable())
            return;
        PostThreadMessageW(threadId_, kQuitMessage, 0, 0);
        thread_.join();
    }

private:
    static constexpr UINT kRunMessage = WM_APP + 0x123;
    static constexpr UINT kQuitMessage = WM_APP + 0x124;

    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM w, LPARAM l)
    {
        return DefWindowProcW(window, message, w, l);
    }

    HWND makeWindow(const wchar_t* title, const RECT& r)
    {
        return CreateWindowExW(WS_EX_NOACTIVATE, L"ws123UiRealWindow", title, WS_OVERLAPPEDWINDOW, r.left, r.top,
                               r.right - r.left, r.bottom - r.top, nullptr, nullptr, GetModuleHandleW(nullptr),
                               nullptr);
    }

    void threadMain()
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = &AppThread::proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ws123UiRealWindow";
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        RegisterClassW(&wc);
        threadId_ = GetCurrentThreadId();
        app_ = makeWindow(L"ws123 ui app", appBounds_);
        other_ = makeWindow(L"ws123 ui otra aplicacion", otherBounds_);
        // Sin activar: ninguna se lleva el primer plano
        ShowWindow(app_, SW_SHOWNOACTIVATE);
        ShowWindow(other_, SW_SHOWNOACTIVATE);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ready_ = true;
        }
        started_.notify_all();
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            if (message.message == kQuitMessage)
                break;
            if (message.message == kRunMessage)
            {
                std::function<void()> job;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    job = std::move(job_);
                }
                const auto start = Clock::now();
                if (job)
                    job();
                lastMs_ = msSince(start);
                done_ = true;
                continue;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        DestroyWindow(other_);
        DestroyWindow(app_);
    }

    RECT appBounds_;
    RECT otherBounds_;
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable started_;
    bool ready_ = false;
    DWORD threadId_ = 0;
    HWND app_ = nullptr;
    HWND other_ = nullptr;
    std::function<void()> job_;
    std::atomic<bool> done_{false};
    std::atomic<double> lastMs_{0.0};
};

struct SyncSpy final : EditorWindowSync
{
    bool placeBelow(std::int64_t editorWindow, void*) override
    {
        calls.push_back(editorWindow);
        return true;
    }
    std::vector<std::int64_t> calls;
};

json editorNode(EditorRig& rig, PluginId id)
{
    const auto raw = rig.rawState();
    if (!raw.contains("editors") || !raw["editors"].contains(toString(id)))
        return nullptr;
    return raw["editors"][toString(id)];
}

int countOutcomes(EditorRig& rig, const std::string& type)
{
    int n = 0;
    for (const auto& o : rig.outcomes)
        n += o.type == type ? 1 : 0;
    return n;
}

/// Las dos ventanas de prueba, en la pantalla virtual 0 y lejos de las reales (aserción previa de bounds).
struct Rects
{
    RECT app;
    RECT other;
};

Rects testRects()
{
    const auto origin = EditorRig::offscreenOrigin();
    Rects r{physicalOf({origin.x + 1300, origin.y, 500, 300}), physicalOf({origin.x + 1300, origin.y + 320, 500, 300})};
    REQUIRE(outsideRealDesktop(r.app));
    REQUIRE(outsideRealDesktop(r.other));
    return r;
}
} // namespace

namespace
{
/// Ventana de nivel superior que NUNCA se muestra (sin WS_VISIBLE, sin ShowWindow): no puede tomar el primer plano ni
/// verse. Vive en su propio hilo con su bucle de mensajes, como la «app» o la ventana del editor de otro proceso.
class HiddenWindowThread
{
public:
    explicit HiddenWindowThread(HWND owner = nullptr) : owner_(owner)
    {
        thread_ = std::thread([this] { threadMain(); });
        std::unique_lock<std::mutex> lock(mutex_);
        started_.wait(lock, [this] { return ready_; });
    }
    ~HiddenWindowThread()
    {
        close();
    }
    HiddenWindowThread(const HiddenWindowThread&) = delete;
    HiddenWindowThread& operator=(const HiddenWindowThread&) = delete;

    HWND hwnd() const noexcept
    {
        return hwnd_;
    }
    /// Destruye la ventana (y termina el hilo).
    void close()
    {
        if (!thread_.joinable())
            return;
        PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
        thread_.join();
    }

private:
    void threadMain()
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ws123UiHiddenWindow";
        RegisterClassW(&wc);
        threadId_ = GetCurrentThreadId();
        // Fuera de todas las pantallas, sin WS_VISIBLE y sin mostrarla nunca
        hwnd_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"ws123UiHiddenWindow", L"ws123 oculta", WS_POPUP,
                                -32000, -32000, 100, 100, owner_, nullptr, GetModuleHandleW(nullptr), nullptr);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ready_ = true;
        }
        started_.notify_all();
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        DestroyWindow(hwnd_);
    }

    HWND owner_;
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable started_;
    bool ready_ = false;
    DWORD threadId_ = 0;
    HWND hwnd_ = nullptr;
};
} // namespace

TEST_CASE("ws123 ui win32: OwnedWindows suelta y recupera las ventanas de otros hilos y respeta el ambito",
          "[ws123][ui][win32]")
{
    // Sólo ventanas ocultas que nunca se muestran: no hay nada que ver ni que pueda tomar el primer plano.
    HiddenWindowThread app;
    REQUIRE(app.hwnd() != nullptr);
    // Dos «editores» de otro hilo con la app como dueña, una ventana del hilo de la app que el SO podría poner como
    // dueña (las IME) y una ventana sin relación
    HiddenWindowThread editorA(app.hwnd());
    HiddenWindowThread editorB(app.hwnd());
    HiddenWindowThread unrelated;
    REQUIRE(GetWindow(editorA.hwnd(), GW_OWNER) == app.hwnd());
    REQUIRE(GetWindow(editorB.hwnd(), GW_OWNER) == app.hwnd());
    REQUIRE(IsWindowVisible(editorA.hwnd()) == 0);

    // En producción el ámbito es «otro proceso»: todo esto es el mismo proceso y no se toca nada
    auto production = OwnedWindows::createNative(OwnedWindows::Scope::OtherProcess);
    CHECK(production->release(app.hwnd()) == 0);
    CHECK(production->held() == 0);
    CHECK(GetWindow(editorA.hwnd(), GW_OWNER) == app.hwnd());

    auto windows = OwnedWindows::createNative(OwnedWindows::Scope::OtherThread);
    const auto start = Clock::now();
    CHECK(windows->release(app.hwnd()) == 2); // todas, visibles u ocultas
    const double releaseMs = msSince(start);
    CHECK(windows->held() == 2);
    CHECK(GetWindow(editorA.hwnd(), GW_OWNER) == nullptr);
    CHECK(GetWindow(editorB.hwnd(), GW_OWNER) == nullptr);
    CHECK(GetWindow(unrelated.hwnd(), GW_OWNER) == nullptr);
    CHECK(windows->release(app.hwnd()) == 0); // ya sueltas: nada que soltar otra vez
    CHECK(windows->held() == 2);
    const auto handles = windows->heldHandles();
    CHECK(handles.size() == 2);

    // Una de ellas muere con el motor caído: se cuenta como «ya no existe»
    editorB.close();
    const auto recoverStart = Clock::now();
    const auto recovery = windows->recover(app.hwnd());
    const double recoverMs = msSince(recoverStart);
    CHECK(recovery.recovered == 1);
    CHECK(recovery.gone == 1);
    CHECK(recovery.failed == 0);
    CHECK(windows->held() == 0);
    CHECK(GetWindow(editorA.hwnd(), GW_OWNER) == app.hwnd());
    std::cout << "[ws123 ui] OwnedWindows (ventanas ocultas de otro hilo): soltar 2 = " << releaseMs
              << " ms, recuperar 1 (1 ya no existe) = " << recoverMs << " ms\n";

    // Sin la app (cerrada): la ventana existe pero no se puede volver a poner dueña
    REQUIRE(windows->release(app.hwnd()) == 1);
    const auto gone = windows->recover(nullptr);
    CHECK(gone.recovered == 0);
    CHECK(gone.failed == 1);
    CHECK(windows->held() == 0);

    // `forget` olvida sin tocar nada (el motor cayó y el SO ya las liberó o destruyó)
    REQUIRE(GetWindow(editorA.hwnd(), GW_OWNER) == nullptr);
    SetWindowLongPtrW(editorA.hwnd(), GWLP_HWNDPARENT,
                      static_cast<LONG_PTR>(reinterpret_cast<std::intptr_t>(app.hwnd())));
    REQUIRE(windows->release(app.hwnd()) == 1);
    windows->forget();
    CHECK(windows->held() == 0);
    CHECK(GetWindow(editorA.hwnd(), GW_OWNER) == nullptr); // forget no recupera
}

TEST_CASE("ws123 ui real: el editor del hueco nace con la app como duena, sin placeBelow ni sondeo",
          "[ws123][ui][real][window]")
{
    double idle = -1.0;
    if (const auto blocker = openBlocker(&idle); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    std::cout << "[ws123 ui] inactividad del usuario al empezar: " << idle << " s; primer plano: pid "
              << test::foregroundPid() << "\n";
    const auto foregroundBefore = test::foregroundPid();

    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    const auto rects = testRects();
    AppThread app(rects.app, rects.other);
    REQUIRE(app.app() != nullptr);

    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    auto spy = std::make_shared<SyncSpy>();
    screen.setWindowSync(spy);
    EditorOwnership ownership(rig.source, OwnedWindows::createNative(OwnedWindows::Scope::OtherThread));
    ownership.setAppWindowProvider([&] { return static_cast<void*>(app.app()); });
    screen.setEditorOwnership(&ownership);
    REQUIRE(rig.source.supportsEditorOwner());
    CHECK(ownership.enabled());
    CHECK(ownership.appWindowNumber() == valueOf(app.app()));

    const auto sent = screen.editorPlacement();
    REQUIRE(placementHazard(sent).empty());
    WS032B_BEFORE_OPEN(screen);
    screen.showPlugin(id, false);
    screen.setAutoOpenAllowed(true);
    REQUIRE(rig.waitFor(
        [&]
        {
            ownership.poll();
            return rig.source.pluginDetail(id).editor == EditorStatus::Visible &&
                   rig.source.pluginDetail(id).placement.owner != 0;
        }));

    // El motor aplicó el dueño que pidió la UI y el SO lo confirma
    const auto node = editorNode(rig, id);
    REQUIRE(node.is_object());
    CHECK(node["owner"].get<std::uint64_t>() == valueOf(app.app()));
    // WS-134: el HWND vigente sale del estado (`editors[id].window`), no del resultado del comando
    CHECK(node["window"].get<std::uint64_t>() == rig.source.pluginDetail(id).placement.window);
    const auto editorWindow = handleOf(static_cast<std::uint64_t>(rig.editorWindowNow(id, "ws123 owner")));
    REQUIRE(IsWindow(editorWindow) != 0);
    CHECK(GetWindow(editorWindow, GW_OWNER) == app.app());
    CHECK(screen.editorOwned());
    CHECK(screen.state().editorWindow.owner == valueOf(app.app()));
    std::cout << "[ws123 ui] editor " << toString(id) << ": owner publicado = " << node["owner"] << " (HWND de la app "
              << valueOf(app.app()) << "), GW_OWNER del SO = " << valueOf(GetWindow(editorWindow, GW_OWNER)) << "\n";

    // Sin respaldo: ni placeBelow ni el sondeo de 250 ms
    rig.settle(600);
    CHECK(spy->calls.empty());
    CHECK_FALSE(screen.watching());
    std::cout << "[ws123 ui] placeBelow: " << spy->calls.size()
              << " llamadas; sondeo de 250 ms en marcha: " << (screen.watching() ? "si" : "no") << "\n";

    // El seguimiento al mover la ventana de la app sigue (editor.show coalescido) y no cambia el dueño
    const auto shows = countOutcomes(rig, "editor.show");
    rig.root->setTopLeftPosition(EditorRig::offscreenOrigin().x + 40, EditorRig::offscreenOrigin().y + 20);
    CHECK(screen.followPending());
    const auto moved = screen.editorPlacement();
    REQUIRE(placementHazard(moved).empty());
    screen.flushFollow();
    REQUIRE(rig.waitFor([&] { return countOutcomes(rig, "editor.show") > shows; }));
    CHECK(editorNode(rig, id)["owner"].get<std::uint64_t>() == valueOf(app.app()));
    CHECK(spy->calls.empty());

    // Minimizar la «app» de prueba (la propia, nunca una ajena): el SO oculta el editor sin editor.hide ni cambiar
    // visibility
    const auto hides = countOutcomes(rig, "editor.hide");
    const auto showsBefore = countOutcomes(rig, "editor.show");
    screen.windowMinimised(true);
    app.post([&] { ShowWindow(app.app(), SW_SHOWMINNOACTIVE); });
    REQUIRE(rig.waitFor([&] { return app.done(); }));
    rig.settle(300);
    CHECK(IsWindowVisible(editorWindow) == 0); // oculto por el SO junto con su dueña
    CHECK(editorNode(rig, id)["visibility"] == "visible");
    CHECK(countOutcomes(rig, "editor.hide") == hides);
    app.post([&] { ShowWindow(app.app(), SW_SHOWNOACTIVATE); });
    REQUIRE(rig.waitFor([&] { return app.done(); }));
    screen.windowMinimised(false);
    rig.settle(300);
    CHECK(IsWindowVisible(editorWindow) != 0);
    CHECK(countOutcomes(rig, "editor.hide") == hides);
    CHECK(countOutcomes(rig, "editor.show") == showsBefore); // restaurar tampoco manda editor.show
    CHECK(editorNode(rig, id)["owner"].get<std::uint64_t>() == valueOf(app.app()));
    std::cout << "[ws123 ui] minimizar/restaurar la app de prueba: editor oculto/visible por el SO; editor.hide: "
              << countOutcomes(rig, "editor.hide") - hides
              << ", editor.show de mas: " << countOutcomes(rig, "editor.show") - showsBefore << "\n";

    // Limpieza
    REQUIRE(rig.source.closeEditor(id) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Closed; }));
    const auto foregroundAfter = test::foregroundPid();
    std::cout << "[ws123 ui] primer plano antes: pid " << foregroundBefore << ", despues: pid " << foregroundAfter
              << (foregroundBefore == foregroundAfter ? " (sin cambios)" : " (CAMBIO)") << "\n";
    CHECK(foregroundBefore == foregroundAfter);
}

namespace
{
/// Una ronda de la medida: pone «otra aplicación» justo encima de la app, bloquea main del motor `delayMs` cargando un
/// plugin lento y mide en el hilo de la app cuánto tarda en traerla al frente (SetWindowPos sin activar) a los 400 ms.
struct RoundResult
{
    double activateMs = 0.0;
    int releases = 0;
    int recoveries = 0;
    double releaseMs = 0.0;
    double recoverMs = 0.0;
    std::uint64_t ownerAfter = 0;
    bool ownedAfter = false;
};

RoundResult slowLoadRound(EditorRig& rig, AppThread& app, EditorOwnership& ownership, PluginId editorPlugin,
                          const char* pluginToAdd, int delayMs)
{
    RoundResult result;
    const auto editorWindow = handleOf(static_cast<std::uint64_t>(rig.source.pluginDetail(editorPlugin).editorWindow));
    // Montaje (con el motor libre): «otra aplicación» queda justo encima de la app y del editor
    app.post(
        [&]
        {
            placeJustAbove(app.other(), editorWindow);
            placeJustAbove(app.other(), app.app());
        });
    REQUIRE(rig.waitFor([&] { return app.done(); }));
    REQUIRE(isAbove(app.other(), app.app()));

    const auto loadsBefore = countOutcomes(rig, "plugin.load");
    const auto releasesBefore = ownership.stats().releases;
    const auto recoveriesBefore = ownership.stats().recoveries;
    probeInstantiateDelayMs() = delayMs;
    const auto channel = rig.source.state().channels.front().id;
    const auto it = std::find_if(rig.source.catalog().begin(), rig.source.catalog().end(),
                                 [&](const PluginDescription& d) { return d.ref.name == pluginToAdd; });
    REQUIRE(it != rig.source.catalog().end());
    const int gap = static_cast<int>(rig.source.state().channels.front().slots.size());
    // El hilo de la app traerá su ventana al frente a los 400 ms, con main del motor ya bloqueado
    app.post(
        [&]
        {
            Sleep(400);
            placeJustAbove(app.app(), app.other());
        });
    REQUIRE(rig.source.addPlugin(channel, it->ref, gap) == CommandResult::Ok); // aquí suelta, antes de encolar
    const bool finished = rig.waitFor(
        [&]
        {
            ownership.poll();
            return app.done() && countOutcomes(rig, "plugin.load") > loadsBefore && !ownership.released();
        },
        std::chrono::seconds(30));
    probeInstantiateDelayMs() = 0;
    REQUIRE(finished);
    result.activateMs = app.lastMs() - 400.0; // el hilo de la app durmió 400 ms antes de lo que se mide
    result.releases = ownership.stats().releases - releasesBefore;
    result.recoveries = ownership.stats().recoveries - recoveriesBefore;
    result.releaseMs = ownership.stats().lastReleaseMs;
    result.recoverMs = ownership.stats().lastRecoverMs;
    rig.settle(300);
    result.ownedAfter = GetWindow(editorWindow, GW_OWNER) == app.app();
    result.ownerAfter = rig.source.pluginDetail(editorPlugin).placement.owner;
    return result;
}
} // namespace

TEST_CASE("ws123 ui real: con main bloqueado 1,5 s la app activada responde al instante porque solto antes",
          "[ws123][ui][real][window]")
{
    double idle = -1.0;
    if (const auto blocker = openBlocker(&idle); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    std::cout << "[ws123 ui] inactividad del usuario al empezar: " << idle << " s; primer plano: pid "
              << test::foregroundPid() << "\n";
    const auto foregroundBefore = test::foregroundPid();

    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    const auto rects = testRects();
    AppThread app(rects.app, rects.other);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    auto spy = std::make_shared<SyncSpy>();
    screen.setWindowSync(spy);
    EditorOwnership ownership(rig.source, OwnedWindows::createNative(OwnedWindows::Scope::OtherThread));
    ownership.setAppWindowProvider([&] { return static_cast<void*>(app.app()); });
    screen.setEditorOwnership(&ownership);
    WS032B_BEFORE_OPEN(screen);
    screen.showPlugin(id, false);
    screen.setAutoOpenAllowed(true);
    REQUIRE(rig.waitFor(
        [&]
        {
            ownership.poll();
            return rig.source.pluginDetail(id).editor == EditorStatus::Visible &&
                   rig.source.pluginDetail(id).placement.owner == valueOf(app.app());
        }));
    const auto editorWindow = handleOf(static_cast<std::uint64_t>(rig.source.pluginDetail(id).editorWindow));
    REQUIRE(GetWindow(editorWindow, GW_OWNER) == app.app());
    rig.settle(300);

    // Ronda 1, sin mitigación (medida de referencia): la app queda congelada mientras main está bloqueado
    ownership.setMitigationEnabled(false);
    const auto control = slowLoadRound(rig, app, ownership, id, kSecondEditorPlugin, 1500);
    ownership.setMitigationEnabled(true);
    REQUIRE(ownership.logic().engineUp());

    // Ronda 2, con la mitigación: suelta antes de enviar plugin.load y recupera con la respuesta
    // (de nuevo con el hueco, que sigue abierto y con dueño)
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).placement.owner == valueOf(app.app()); }));
    rig.settle(400);
    ownership.poll();
    const auto mitigated = slowLoadRound(rig, app, ownership, id, kSecondEditorPlugin, 1500);

    std::cout
        << "[ws123 ui] app traida al frente con main del motor bloqueado 1500 ms (plugin.load de un plugin lento):\n"
        << "[ws123 ui]   sin mitigacion: " << control.activateMs << " ms\n"
        << "[ws123 ui]   con mitigacion: " << mitigated.activateMs << " ms (soltar: " << mitigated.releaseMs
        << " ms, recuperar: " << mitigated.recoverMs << " ms; sueltas: " << mitigated.releases
        << ", recuperadas: " << mitigated.recoveries << ")\n"
        << "[ws123 ui]   despues: editor con dueno en el SO = " << (mitigated.ownedAfter ? "si" : "NO")
        << ", owner publicado = " << mitigated.ownerAfter << " (app " << valueOf(app.app()) << ")\n";

    CHECK(control.activateMs >
          500.0); // sin la mitigación el acoplamiento congela a la app (medida del motor: ~1300 ms)
    CHECK(mitigated.activateMs < 50.0);
    CHECK(mitigated.releases == 1);
    CHECK(mitigated.recoveries == 1);
    CHECK(mitigated.releaseMs < 50.0);
    CHECK(mitigated.recoverMs < 50.0);
    CHECK(mitigated.ownedAfter);
    CHECK(mitigated.ownerAfter == valueOf(app.app()));
    CHECK(screen.editorOwned());
    CHECK_FALSE(screen.watching());

    REQUIRE(rig.source.closeEditor(id) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Closed; }));
    const auto foregroundAfter = test::foregroundPid();
    std::cout << "[ws123 ui] primer plano antes: pid " << foregroundBefore << ", despues: pid " << foregroundAfter
              << (foregroundBefore == foregroundAfter ? " (sin cambios)" : " (CAMBIO)") << "\n";
    CHECK(foregroundBefore == foregroundAfter);
}

TEST_CASE("ws123 ui real: capa reactiva, main bloqueado sin aviso, la suelta va en hilo auxiliar y la app responde",
          "[ws123][ui][real][window]")
{
    double idle = -1.0;
    if (const auto blocker = openBlocker(&idle); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    std::cout << "[ws123 ui] inactividad al empezar: " << idle << " s; primer plano: pid " << test::foregroundPid()
              << "\n";
    const auto foregroundBefore = test::foregroundPid();
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    const auto rects = testRects();
    AppThread app(rects.app, rects.other);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    EditorOwnership ownership(rig.source, OwnedWindows::createNative(OwnedWindows::Scope::OtherThread));
    ownership.setAppWindowProvider([&] { return static_cast<void*>(app.app()); });
    screen.setEditorOwnership(&ownership);
    WS032B_BEFORE_OPEN(screen);
    screen.showPlugin(id, false);
    screen.setAutoOpenAllowed(true);
    REQUIRE(rig.waitFor(
        [&]
        {
            ownership.poll();
            return rig.source.pluginDetail(id).placement.owner == valueOf(app.app());
        }));
    const auto editorWindow = handleOf(static_cast<std::uint64_t>(rig.source.pluginDetail(id).editorWindow));
    app.post(
        [&]
        {
            placeJustAbove(app.other(), editorWindow);
            placeJustAbove(app.other(), app.app());
        });
    REQUIRE(rig.waitFor([&] { return app.done(); }));

    // El vigilante ve main ocupado (pong.busy) y suelta desde un hilo auxiliar; el hilo de la UI no espera
    LinkEvent busy;
    busy.kind = LinkEvent::Kind::Pong;
    busy.busy = true;
    const auto t0 = Clock::now();
    ownership.onLink(busy);
    const double callMs = msSince(t0);
    ownership.waitBackground();
    const double releaseMs = ownership.stats().lastReleaseMs;
    REQUIRE(ownership.released());
    CHECK(GetWindow(editorWindow, GW_OWNER) == nullptr);

    // Main del motor (este hilo) bloqueado 1,5 s sin aviso; la app se trae al frente a los 300 ms
    app.post(
        [&]
        {
            Sleep(300);
            placeJustAbove(app.app(), app.other());
        });
    Sleep(1500);
    REQUIRE(rig.waitFor([&] { return app.done(); }));
    const double activateMs = app.lastMs() - 300.0;
    std::cout << "[ws123 ui] reactiva: llamada en el hilo de la UI " << callMs << " ms, suelta en el hilo auxiliar "
              << releaseMs << " ms, app traida al frente con main bloqueado 1500 ms: " << activateMs << " ms\n";
    CHECK(callMs < 50.0);
    CHECK(activateMs < 50.0);

    // Vuelve el pong normal: recupera
    LinkEvent normal;
    normal.kind = LinkEvent::Kind::Pong;
    ownership.onLink(normal);
    CHECK_FALSE(ownership.released());
    CHECK(GetWindow(editorWindow, GW_OWNER) == app.app());
    REQUIRE(rig.source.closeEditor(id) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Closed; }));
    const auto foregroundAfter = test::foregroundPid();
    std::cout << "[ws123 ui] primer plano antes: pid " << foregroundBefore << ", despues: pid " << foregroundAfter
              << (foregroundBefore == foregroundAfter ? " (sin cambios)" : " (CAMBIO)") << "\n";
}

#endif // _WIN32
