// WS-243 (B): test de regresión del fallo de memoria de WS-242 en EditorWindowSync_mac.mm (corregido en 86d81562). El
// bloque de NSNotificationCenter capturaba por referencia variables de la pila de startObserving(): el primer aviso
// real del sistema leía memoria liberada y la app se cerraba. Ningún test lo vio porque ninguno publicaba avisos
// reales. Éste crea la sincronización nativa, registra un manejador, ENSUCIA la pila (para que el marco ya muerto de
// startObserving no conserve por casualidad sus valores), publica a mano avisos reales en los centros de notificación
// y deja correr la cola principal; comprueba el evento recibido, que varios avisos de un ciclo valen por uno, que al
// quitar el manejador no llega nada y que destruir el objeto con avisos en cola no falla. Sin ventanas. Sólo macOS (el
// archivo sólo se compila allí). Nombres de TEST_CASE en ASCII.

#include "backlinedsp/ui/EditorWindowSync.h"

#include <catch2/catch_test_macros.hpp>

#import <AppKit/AppKit.h>
#import <CoreFoundation/CoreFoundation.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

using namespace backlinedsp::ui;
using SystemEvent = EditorWindowSync::SystemEvent;

namespace
{
/// Escribe un patrón en 64 KB de pila por debajo del marco de quien llama: el marco ya muerto de startObserving() (y
/// del lambda `watch`) queda con basura, como en la app tras unos cuantos ciclos del bucle de mensajes.
[[gnu::noinline]] void scribbleStack()
{
    volatile unsigned char junk[64 * 1024];
    for (std::size_t i = 0; i < sizeof(junk); ++i)
        junk[i] = 0xA5;
    (void)junk[sizeof(junk) - 1];
}

/// Deja correr el bucle del hilo principal (y con él la cola principal de GCD, donde van los avisos diferidos).
void drainMainQueue()
{
    for (int i = 0; i < 5; ++i)
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
}

void postLocal(NSNotificationName name)
{
    [[NSNotificationCenter defaultCenter] postNotificationName:name object:nil];
}

std::size_t count(const std::vector<SystemEvent>& events, SystemEvent kind)
{
    return static_cast<std::size_t>(std::count(events.begin(), events.end(), kind));
}
} // namespace

TEST_CASE("ws243 sync: real system notices reach the handler, stop after removal and survive destruction",
          "[ws243][ws242][sync]")
{
    @autoreleasepool
    {
        [NSApplication sharedApplication]; // como en la app (el monitor de ratón lo necesita); no muestra nada
        auto sync = EditorWindowSync::createNative();
        REQUIRE(sync != nullptr);
        std::vector<SystemEvent> got;
        sync->setEventHandler([&got](SystemEvent event) { got.push_back(event); });
        scribbleStack();
        drainMainQueue();
        got.clear(); // por si el sistema avisó de algo real mientras tanto

        // Activación de la app: Reordered, diferido a la cola principal (no llega dentro del aviso).
        postLocal(NSApplicationDidBecomeActiveNotification);
        CHECK(got.empty());
        drainMainQueue();
        CHECK(count(got, SystemEvent::Reordered) == 1);
        CHECK(count(got, SystemEvent::SpaceChanged) == 0);

        // Cambio de pantalla de una ventana: SpaceChanged.
        got.clear();
        scribbleStack();
        postLocal(NSWindowDidChangeScreenNotification);
        drainMainQueue();
        CHECK(count(got, SystemEvent::SpaceChanged) == 1);
        CHECK(count(got, SystemEvent::Reordered) == 0);

        // Cambio de Space (centro de NSWorkspace): SpaceChanged.
        got.clear();
        [[[NSWorkspace sharedWorkspace] notificationCenter]
            postNotificationName:NSWorkspaceActiveSpaceDidChangeNotification
                          object:nil];
        drainMainQueue();
        CHECK(count(got, SystemEvent::SpaceChanged) == 1);

        // Varios avisos del mismo ciclo valen por uno de cada clase.
        got.clear();
        postLocal(NSApplicationDidBecomeActiveNotification);
        postLocal(NSWindowDidBecomeKeyNotification);
        postLocal(NSWindowDidBecomeMainNotification);
        postLocal(NSWindowDidEnterFullScreenNotification);
        postLocal(NSWindowDidExitFullScreenNotification);
        drainMainQueue();
        CHECK(count(got, SystemEvent::Reordered) == 1);
        CHECK(count(got, SystemEvent::SpaceChanged) == 1);

        // Sin manejador: ya no llega nada.
        got.clear();
        sync->setEventHandler({});
        scribbleStack();
        postLocal(NSApplicationDidBecomeActiveNotification);
        postLocal(NSWindowDidChangeScreenNotification);
        drainMainQueue();
        CHECK(got.empty());

        // Destruir con avisos en cola: los bloques diferidos ya no encuentran la sincronización y no hacen nada.
        sync->setEventHandler([&got](SystemEvent event) { got.push_back(event); });
        scribbleStack();
        postLocal(NSApplicationDidBecomeActiveNotification);
        postLocal(NSWindowDidChangeScreenNotification);
        sync.reset(); // los dos avisos siguen en la cola principal
        drainMainQueue();
        CHECK(got.empty());
        // Y con el objeto destruido, un aviso nuevo tampoco llega a nada (los observadores se quitaron).
        postLocal(NSApplicationDidBecomeActiveNotification);
        drainMainQueue();
        CHECK(got.empty());
    }
}
