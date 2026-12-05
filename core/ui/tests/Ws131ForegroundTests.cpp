// WS-131: prueba de que la vigilancia de primer plano de las pruebas reales de la interfaz FALLA ante un robo de
// verdad. Oculta (`[.][ws131-provoke]`) y marcada `[!shouldfail]`: pasa sólo si WS_NO_FOREGROUND_STEAL() hace fallar el
// test. Si el robo no se produce (el sistema no deja activar la ventana), Catch2 da el test por fallido: no puede dar
// un falso verde. Una ventana propia y vacía, fuera del escritorio real (a la derecha de todas las pantallas), se
// activa a propósito unos 150 ms (> kQuickReturnMs) y se devuelve el primer plano a la aplicación anterior. Por eso
// sólo se ejecuta con el usuario inactivo y con el primer plano en nada, en esta app o en un anfitrión de agentes
// (windowTestBlocker). Sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "WindowTestGate.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <iostream>
#include <thread>

#if defined(_WIN32)

using namespace backlinedsp;

namespace
{
LRESULT CALLBACK provokeProc(HWND window, UINT message, WPARAM w, LPARAM l)
{
    return DefWindowProcW(window, message, w, l);
}

void pump(std::chrono::milliseconds duration)
{
    const auto end = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < end)
    {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != 0)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
} // namespace

TEST_CASE("ws131 provoke: a window of ours that keeps the foreground makes the watched test fail",
          "[.][ws131-provoke][!shouldfail]")
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
    HWND before = GetForegroundWindow();
    if (before == nullptr || test::foregroundPid() == test::thisPid())
        SKIP("no hay una aplicación ajena en primer plano que robar (nada que provocar)");
    WS_NO_FOREGROUND_STEAL();

    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = provokeProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"ws131_provoke";
    RegisterClassW(&windowClass);
    // Fuera del escritorio real: a la derecha de todas las pantallas
    const int x = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 400;
    const int y = GetSystemMetrics(SM_YVIRTUALSCREEN) + 100;
    REQUIRE(x > GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN));
    HWND mine = CreateWindowExW(WS_EX_TOOLWINDOW, windowClass.lpszClassName, L"ws131 provoke", WS_POPUP | WS_VISIBLE, x,
                                y, 200, 120, nullptr, nullptr, windowClass.hInstance, nullptr);
    REQUIRE(mine != nullptr);

    SetForegroundWindow(mine);
    pump(std::chrono::milliseconds(150));
    const bool took = test::foregroundPid() == test::thisPid();
    std::cout << "[ws131-provoke] la ventana propia llegó a primer plano: " << (took ? "sí" : "no") << std::endl;

    // Se devuelve el primer plano a la aplicación anterior y se limpia
    if (IsWindow(before) != 0)
        SetForegroundWindow(before);
    pump(std::chrono::milliseconds(100));
    DestroyWindow(mine);
    UnregisterClassW(windowClass.lpszClassName, windowClass.hInstance);
    std::cout << "[ws131-provoke] primer plano devuelto a pid " << test::foregroundPid() << std::endl;
}

#endif
