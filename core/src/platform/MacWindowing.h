#pragma once

// WS-242: lo que el proceso motor necesita de AppKit en macOS para que el editor incrustado parezca parte de la app
// (el editor vive en una ventana del motor, ADR-0003; la app la coloca con EditorWindowSync_mac.mm).
//
//  - Política de activación *accessory*: el motor (`--engine`, `--headless`) no sale en el Dock ni en Cmd+Tab, no tiene
//    menú propio en la barra de menús y no se puede cerrar desde el Dock. Se fija en `initialise()`, antes de que el
//    bucle de mensajes llame a `finishLaunching` (así el icono nunca llega a aparecer).
//  - Cmd+Q con el editor en primer plano (el motor activo) cierra la APP, no el motor: el elemento «Salir» del menú que
//    JUCE crea en el motor se redirige a la app madre (mismo bundle). La orden de cierre del sistema (cierre de sesión)
//    no se toca.
//  - El número de ventana (`windowNumber`) de la ventana del editor: es global en el servidor de ventanas, así que la
//    app puede ordenar su ventana respecto a ella (`-[NSWindow orderWindow:relativeTo:]`, API pública).
//  - El editor incrustado (sin marco) se mueve al escritorio (Space) activo al mostrarse o recolocarse si estaba en
//    otro (pantalla completa de la app, cambio de Space).
//
// Sin APIs privadas. Fuera de macOS todo es una función vacía (valores neutros). Nada de esto corre en el hilo de
// audio: todo es @thread main (el hilo de mensajes de JUCE, que en macOS es el hilo principal de AppKit).

#include <cstdint>

namespace backlinedsp::macwin
{
#if defined(__APPLE__)
/// Pone el proceso en `NSApplicationActivationPolicyAccessory`. true si el proceso queda con esa política.
/// @thread main
bool useAccessoryActivationPolicy();
/// true si el proceso tiene la política *accessory*. @thread main
bool isAccessoryProcess();
/// Redirige (en el siguiente ciclo del bucle de mensajes, cuando JUCE ya creó el menú) el «Salir» (Cmd+Q) del menú del
/// proceso a forwardQuitToParentApp(); si no hay app madre, el «Salir» hace lo de siempre. @thread main
void installQuitForwarding();
/// Pide a la app madre (proceso padre con el mismo identificador de bundle) que se cierre, como si el usuario hubiera
/// pulsado Cmd+Q en ella. true si se la encontró (se le envió la orden); false si no hay app madre (motor suelto,
/// pruebas): entonces quien llama decide. @thread main
bool forwardQuitToParentApp();
/// Número de ventana del servidor de ventanas de la ventana de `nsView` (el `getWindowHandle()` de JUCE en macOS);
/// 0 si no hay vista, ventana o número. @thread main
std::uint64_t windowNumberForView(void* nsView);
/// Editor incrustado: la ventana de `nsView` pasa al Space activo cuando se muestra (además de lo que JUCE ya pone).
/// @thread main
void prepareDockedEditorWindow(void* nsView);
/// Si la ventana de `nsView` está visible y no está en el Space activo, la trae a él sin activarla. true si la movió.
/// @thread main
bool bringToActiveSpace(void* nsView);
#else
inline bool useAccessoryActivationPolicy()
{
    return false;
}
inline bool isAccessoryProcess()
{
    return false;
}
inline void installQuitForwarding()
{
}
inline bool forwardQuitToParentApp()
{
    return false;
}
inline std::uint64_t windowNumberForView(void*)
{
    return 0;
}
inline void prepareDockedEditorWindow(void*)
{
}
inline bool bringToActiveSpace(void*)
{
    return false;
}
#endif
} // namespace backlinedsp::macwin
