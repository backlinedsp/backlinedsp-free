// WS-242: AppKit en el proceso motor (macOS). Ver MacWindowing.h. Se compila con ARC (core/CMakeLists.txt).

#include "platform/MacWindowing.h"

#import <AppKit/AppKit.h>

#include <unistd.h>

// «Salir» del menú del motor: la app madre se cierra (y ella cierra el motor con `engine.shutdown`).
@interface BacklineDSPEngineQuitForwarder : NSObject
- (void)forwardQuit:(id)sender;
@end

@implementation BacklineDSPEngineQuitForwarder
- (void)forwardQuit:(id)sender
{
    if (!backlinedsp::macwin::forwardQuitToParentApp())
        [NSApp terminate:sender]; // sin app madre (motor suelto): lo de siempre
}
@end

namespace backlinedsp::macwin
{
namespace
{
BacklineDSPEngineQuitForwarder* quitForwarder()
{
    static BacklineDSPEngineQuitForwarder* forwarder = [[BacklineDSPEngineQuitForwarder alloc] init];
    return forwarder; // el destino de un NSMenuItem es débil: vive lo que el proceso
}

int redirectQuitItems(NSMenu* menu)
{
    int redirected = 0;
    for (NSMenuItem* item in [menu itemArray])
    {
        if ([item action] == @selector(terminate:))
        {
            [item setTarget:quitForwarder()];
            [item setAction:@selector(forwardQuit:)];
            ++redirected;
        }
        if (NSMenu* sub = [item submenu])
            redirected += redirectQuitItems(sub);
    }
    return redirected;
}

NSWindow* windowOf(void* nsView)
{
    if (nsView == nullptr)
        return nil;
    id object = (__bridge id)nsView;
    if (![object isKindOfClass:[NSView class]])
        return nil;
    return [(NSView*)object window];
}
} // namespace

bool useAccessoryActivationPolicy()
{
    [NSApplication sharedApplication]; // JUCE ya la creó; por si acaso
    if ([NSApp activationPolicy] != NSApplicationActivationPolicyAccessory)
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    return isAccessoryProcess();
}

bool isAccessoryProcess()
{
    return NSApp != nil && [NSApp activationPolicy] == NSApplicationActivationPolicyAccessory;
}

void installQuitForwarding()
{
    // JUCE crea el menú principal justo después de `initialise()` (initialiseMacMainMenu): se redirige cuando el bucle
    // de mensajes ya corre.
    dispatch_async(dispatch_get_main_queue(), ^{
      if (NSMenu* menu = [NSApp mainMenu])
          redirectQuitItems(menu);
    });
}

bool forwardQuitToParentApp()
{
    NSString* own = [[NSBundle mainBundle] bundleIdentifier];
    if (own == nil)
        return false;
    NSRunningApplication* parent = [NSRunningApplication runningApplicationWithProcessIdentifier:getppid()];
    if (parent == nil || ![own isEqualToString:[parent bundleIdentifier]] ||
        [parent processIdentifier] == [[NSProcessInfo processInfo] processIdentifier])
        return false;
    // Aunque el sistema no la entregue (la app ya está cerrándose), el motor de una app viva no se cierra por su
    // cuenta: lo cierra ella con `engine.shutdown` (WS-198).
    [parent terminate];
    return true;
}

std::uint64_t windowNumberForView(void* nsView)
{
    NSWindow* window = windowOf(nsView);
    if (window == nil)
        return 0;
    const NSInteger number = [window windowNumber];
    return number > 0 ? static_cast<std::uint64_t>(number) : 0;
}

void prepareDockedEditorWindow(void* nsView)
{
    NSWindow* window = windowOf(nsView);
    if (window == nil)
        return;
    // JUCE pone FullScreenAuxiliary a una ventana sin marco; con MoveToActiveSpace, al mostrarse (orderFront) pasa al
    // Space activo en lugar de quedarse en el que nació (p. ej. la app en pantalla completa).
    NSWindowCollectionBehavior behavior = [window collectionBehavior];
    behavior &= ~NSWindowCollectionBehaviorCanJoinAllSpaces; // excluyente con MoveToActiveSpace
    behavior |= NSWindowCollectionBehaviorMoveToActiveSpace | NSWindowCollectionBehaviorFullScreenAuxiliary;
    [window setCollectionBehavior:behavior];
}

bool bringToActiveSpace(void* nsView)
{
    NSWindow* window = windowOf(nsView);
    if (window == nil || ![window isVisible] || [window isOnActiveSpace])
        return false;
    [window orderFront:nil]; // sin activar: no roba el primer plano
    return [window isOnActiveSpace];
}
} // namespace backlinedsp::macwin
