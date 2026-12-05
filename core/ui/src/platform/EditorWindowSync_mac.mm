// WS-242: orden Z del editor incrustado en macOS. Ver EditorWindowSync.h. Se compila con ARC (core/ui/CMakeLists.txt).
//
// El editor es una ventana del proceso motor (accessory, nivel normal). La app pone su ventana justo DEBAJO de la del
// editor con `-[NSWindow orderWindow:NSWindowBelow relativeTo:]` (API pública; el número de ventana es global en el
// servidor de ventanas). No se toca el nivel de ninguna ventana: así, cuando el usuario cambia a otra aplicación, ésta
// sube sobre la app y sobre el editor como sobre cualquier ventana normal (el editor nunca tapa otras apps).
// Avisos (todos en el hilo principal y diferidos un ciclo, para correr cuando AppKit ya ordenó las ventanas):
//  - Reordered: la app se activa, se pulsa en cualquiera de sus ventanas, una pasa a ser la clave o la principal, se
//    minimiza o restaura, la app se oculta o se muestra.
//  - SpaceChanged: cambia el Space activo, una ventana entra o sale de pantalla completa o cambia de pantalla.

#include "backlinedsp/ui/EditorWindowSync.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include <limits>
#include <utility>
#include <vector>

namespace backlinedsp::ui
{
namespace
{
NSWindow* windowOf(void* appView)
{
    if (appView == nullptr)
        return nil;
    id object = (__bridge id)appView;
    if ([object isKindOfClass:[NSWindow class]])
        return (NSWindow*)object;
    if ([object isKindOfClass:[NSView class]])
        return [(NSView*)object window];
    return nil;
}

bool validNumber(std::int64_t number)
{
    return number > 0 && number <= static_cast<std::int64_t>(std::numeric_limits<CGWindowID>::max());
}

/// -1: la ventana no existe; 0: existe pero no está en pantalla (oculta u otro Space); 1: en pantalla. Sólo lee la
/// lista pública del servidor de ventanas (sin nombres: no hace falta el permiso de grabación de pantalla).
int windowOnScreen(std::int64_t number)
{
    CFArrayRef list = CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow, static_cast<CGWindowID>(number));
    if (list == nullptr)
        return -1;
    int result = -1;
    if (CFArrayGetCount(list) > 0)
    {
        const auto info = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, 0));
        const auto onscreen = static_cast<CFBooleanRef>(CFDictionaryGetValue(info, kCGWindowIsOnscreen));
        result = onscreen != nullptr && CFBooleanGetValue(onscreen) ? 1 : 0; // ausente = fuera de pantalla
    }
    CFRelease(list);
    return result;
}

/// Recibe los avisos del sistema y los entrega al manejador. Los bloques sólo guardan un weak_ptr: si la
/// sincronización se destruye antes de que corran, no hacen nada.
struct Relay
{
    EditorWindowSync::EventHandler handler;
    bool pending[2] = {false, false};

    void post(const std::weak_ptr<Relay>& self, EditorWindowSync::SystemEvent event)
    {
        auto& flag = pending[static_cast<int>(event)];
        if (flag)
            return; // ya hay uno en cola: varios avisos del mismo ciclo valen por uno
        flag = true;
        dispatch_async(dispatch_get_main_queue(), ^{
          if (const auto relay = self.lock())
          {
              relay->pending[static_cast<int>(event)] = false;
              if (relay->handler)
                  relay->handler(event);
          }
        });
    }
};

class MacEditorWindowSync final : public EditorWindowSync
{
public:
    ~MacEditorWindowSync() override
    {
        stopObserving();
    }

    bool placeBelow(std::int64_t editorWindow, void* appWindow) override
    {
        NSWindow* app = windowOf(appWindow);
        if (app == nil || !validNumber(editorWindow) || [app windowNumber] == editorWindow)
            return false;
        if (![app isVisible] || [app isMiniaturized])
            return false;
        if (windowOnScreen(editorWindow) != 1)
            return false; // editor oculto, cerrado o en otro Space: no se ordena respecto a él
        // La app justo detrás del editor, sin activar nada, sin mover ni cambiar el tamaño.
        [app orderWindow:NSWindowBelow relativeTo:static_cast<NSInteger>(editorWindow)];
        return true;
    }

    void setEventHandler(EventHandler handler) override
    {
        const bool wanted = static_cast<bool>(handler);
        relay_->handler = std::move(handler);
        if (wanted && !observing_)
            startObserving();
        else if (!wanted && observing_)
            stopObserving();
    }

    bool appConcealed(void* appWindow) override
    {
        return windowOf(appWindow) != nil && [NSApp isHidden];
    }

    bool editorOffActiveSpace(std::int64_t editorWindow, void* appWindow) override
    {
        NSWindow* app = windowOf(appWindow);
        if (app == nil || !validNumber(editorWindow) || ![app isVisible] || [app isMiniaturized] ||
            ![app isOnActiveSpace] || [NSApp isHidden])
            return false;
        return windowOnScreen(editorWindow) == 0;
    }

private:
    void startObserving()
    {
        observing_ = true;
        const std::weak_ptr<Relay> weak = relay_;
        // WS-242 (corrección): captura POR VALOR. Con [&] el bloque guardaba referencias a `weak` y a `event`, que
        // mueren al volver de esta función: el primer aviso del sistema leía memoria liberada y la app se cerraba
        // (informes de cierre del 2026-11-21, EXC_BAD_ACCESS en este bloque).
        const auto watch = [this, weak](NSNotificationCenter* center, NSNotificationName name, SystemEvent event)
        {
            const std::weak_ptr<Relay> relay = weak; // copias locales: el bloque las copia a su vez
            const SystemEvent kind = event;
            id token = [center addObserverForName:name
                                           object:nil
                                            queue:nil
                                       usingBlock:^(NSNotification*) {
                                         if (const auto alive = relay.lock())
                                             alive->post(relay, kind);
                                       }];
            tokens_.push_back({center, token});
        };
        NSNotificationCenter* local = [NSNotificationCenter defaultCenter];
        for (NSNotificationName name : {NSApplicationDidBecomeActiveNotification, NSApplicationDidHideNotification,
                                        NSApplicationDidUnhideNotification, NSWindowDidBecomeKeyNotification,
                                        NSWindowDidBecomeMainNotification, NSWindowDidMiniaturizeNotification,
                                        NSWindowDidDeminiaturizeNotification})
            watch(local, name, SystemEvent::Reordered);
        for (NSNotificationName name : {NSWindowDidEnterFullScreenNotification, NSWindowDidExitFullScreenNotification,
                                        NSWindowDidChangeScreenNotification})
            watch(local, name, SystemEvent::SpaceChanged);
        watch([[NSWorkspace sharedWorkspace] notificationCenter], NSWorkspaceActiveSpaceDidChangeNotification,
              SystemEvent::SpaceChanged);
        // Un clic en una ventana de la app la sube sobre el editor aunque la app ya estuviera activa (sin cambio de
        // foco): se vuelve a colocar justo después de que AppKit despache el clic.
        mouseMonitor_ = [NSEvent
            addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown |
                                                 NSEventMaskOtherMouseDown
                                         handler:^NSEvent*(NSEvent* event) {
                                           if (const auto relay = weak.lock())
                                               relay->post(weak, SystemEvent::Reordered);
                                           return event;
                                         }];
    }

    void stopObserving()
    {
        for (auto& [center, token] : tokens_)
            [center removeObserver:token];
        tokens_.clear();
        if (mouseMonitor_ != nil)
            [NSEvent removeMonitor:mouseMonitor_];
        mouseMonitor_ = nil;
        observing_ = false;
    }

    std::shared_ptr<Relay> relay_ = std::make_shared<Relay>();
    std::vector<std::pair<NSNotificationCenter*, id>> tokens_;
    id mouseMonitor_ = nil;
    bool observing_ = false;
};
} // namespace

std::shared_ptr<EditorWindowSync> EditorWindowSync::createNative()
{
    return std::make_shared<MacEditorWindowSync>();
}
} // namespace backlinedsp::ui
