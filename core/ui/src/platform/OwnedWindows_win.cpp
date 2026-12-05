// WS-123 (UI): soltar y recuperar las ventanas owned de otros procesos en Windows. Ver OwnedWindows.h.

#include "backlinedsp/ui/OwnedWindows.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
std::uint64_t valueOf(HWND window)
{
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(window));
}

class WindowsOwnedWindows final : public OwnedWindows
{
public:
    explicit WindowsOwnedWindows(Scope scope) : scope_(scope)
    {
    }

    int release(void* appWindow) override
    {
        const auto app = static_cast<HWND>(appWindow);
        if (app == nullptr || ::IsWindow(app) == 0)
            return 0;
        struct Search
        {
            HWND app;
            DWORD appThread;
            DWORD appPid;
            Scope scope;
            std::vector<HWND> found;
        } search{app, 0, 0, scope_, {}};
        search.appThread = ::GetWindowThreadProcessId(app, &search.appPid);
        ::EnumWindows(
            [](HWND window, LPARAM data) -> BOOL
            {
                auto* s = reinterpret_cast<Search*>(data);
                if (::GetWindow(window, GW_OWNER) != s->app)
                    return TRUE;
                DWORD pid = 0;
                const DWORD thread = ::GetWindowThreadProcessId(window, &pid);
                const bool other = s->scope == Scope::OtherProcess ? pid != s->appPid : thread != s->appThread;
                if (other)
                    s->found.push_back(window);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&search));
        int released = 0;
        for (const HWND window : search.found)
        {
            ::SetWindowLongPtrW(window, GWLP_HWNDPARENT, 0);
            if (::GetWindow(window, GW_OWNER) != nullptr)
                continue; // el SO no lo soltó: no se recordará, no se recupera
            if (std::find(held_.begin(), held_.end(), window) == held_.end())
                held_.push_back(window);
            ++released;
        }
        return released;
    }

    Recovery recover(void* appWindow) override
    {
        Recovery result;
        const auto app = static_cast<HWND>(appWindow);
        const bool appAlive = app != nullptr && ::IsWindow(app) != 0;
        for (const HWND window : held_)
        {
            if (::IsWindow(window) == 0)
            {
                ++result.gone;
                continue;
            }
            if (!appAlive)
            {
                ++result.failed;
                continue;
            }
            ::SetWindowLongPtrW(window, GWLP_HWNDPARENT, static_cast<LONG_PTR>(reinterpret_cast<std::intptr_t>(app)));
            if (::GetWindow(window, GW_OWNER) != app)
            {
                ++result.failed;
                continue;
            }
            // Cambiar de dueña no reordena: la app queda justo DEBAJO de su ventana owned, sin activar ninguna
            ::SetWindowPos(app, window, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
            ++result.recovered;
        }
        held_.clear();
        return result;
    }

    [[nodiscard]] int held() const override
    {
        return static_cast<int>(held_.size());
    }

    void forget() override
    {
        held_.clear();
    }

    [[nodiscard]] std::vector<std::uint64_t> heldHandles() const override
    {
        std::vector<std::uint64_t> out;
        for (const HWND window : held_)
            out.push_back(valueOf(window));
        return out;
    }

private:
    Scope scope_;
    std::vector<HWND> held_;
};
} // namespace

std::shared_ptr<OwnedWindows> OwnedWindows::createNative(Scope scope)
{
    return std::make_shared<WindowsOwnedWindows>(scope);
}
} // namespace backlinedsp::ui
