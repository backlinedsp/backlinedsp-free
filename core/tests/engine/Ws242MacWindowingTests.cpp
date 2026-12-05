// WS-242: AppKit del proceso motor en macOS (platform/MacWindowing.h). Sin ventanas: sólo la política de activación
// del propio proceso de pruebas (accessory: no sale en el Dock ni roba nada), el reenvío de Cmd+Q sin app madre del
// mismo bundle y los valores neutros sin vista. Fuera de macOS, las funciones vacías. Nombres de TEST_CASE en ASCII.

#include "platform/MacWindowing.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;

TEST_CASE("ws242: sin vista no hay numero de ventana ni Space que mover", "[ws242]")
{
    CHECK(macwin::windowNumberForView(nullptr) == 0);
    CHECK_FALSE(macwin::bringToActiveSpace(nullptr));
    macwin::prepareDockedEditorWindow(nullptr); // no hace nada ni falla
}

TEST_CASE("ws242: Cmd+Q sin app madre del mismo bundle no se reenvia", "[ws242]")
{
    // El padre del proceso de pruebas es ctest o la consola, nunca una app BacklineDSP: quien llama cierra como
    // siempre.
    CHECK_FALSE(macwin::forwardQuitToParentApp());
}

TEST_CASE("ws242: politica accessory del proceso motor", "[ws242]")
{
#if defined(__APPLE__)
    CHECK(macwin::useAccessoryActivationPolicy());
    CHECK(macwin::isAccessoryProcess());
    CHECK(macwin::useAccessoryActivationPolicy()); // idempotente
    macwin::installQuitForwarding();               // diferido: sin bucle de mensajes, no hace nada aquí
#else
    CHECK_FALSE(macwin::useAccessoryActivationPolicy());
    CHECK_FALSE(macwin::isAccessoryProcess());
    macwin::installQuitForwarding();
#endif
}
