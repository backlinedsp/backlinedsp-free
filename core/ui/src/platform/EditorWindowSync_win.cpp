// WS-092: orden Z del editor incrustado en Windows. Ver EditorWindowSync.h.

#include "backlinedsp/ui/EditorWindowSync.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace backlinedsp::ui
{
namespace
{
class WindowsEditorWindowSync final : public EditorWindowSync
{
public:
    bool placeBelow(std::int64_t editorWindow, void* appWindow) override
    {
        if (editorWindow == 0 || appWindow == nullptr)
            return false;
        const auto editor = reinterpret_cast<HWND>(static_cast<std::intptr_t>(editorWindow));
        const auto app = static_cast<HWND>(appWindow);
        if (!::IsWindow(editor) || !::IsWindow(app) || editor == app)
            return false;
        // La app justo detrás del editor, sin moverla, sin cambiarle el tamaño y sin activar ninguna de las dos.
        return ::SetWindowPos(app, editor, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE) != 0;
    }
};
} // namespace

std::shared_ptr<EditorWindowSync> EditorWindowSync::createNative()
{
    return std::make_shared<WindowsEditorWindowSync>();
}
} // namespace backlinedsp::ui
