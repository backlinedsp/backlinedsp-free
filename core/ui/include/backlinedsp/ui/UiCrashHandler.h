#pragma once

// WS-198 (c1): red de seguridad del proceso de la INTERFAZ (no del motor). Una excepción C++ que nadie captura llega a
// `std::terminate`; el manejador anota el motivo (`what()`) en `<datos>/logs/ui-crash-<fecha>.txt` y termina como
// siempre (llama al manejador anterior, que aborta). La recuperación NO es seguir ejecutando: es el relanzamiento de la
// interfaz por el motor (WS-198 a/b), que sigue sonando mientras tanto.
//
// Por qué no `JUCE_CATCH_UNHANDLED_EXCEPTIONS` (ADR-0003, enmienda de WS-198, pregunta 6): con 1, una excepción que
// escapa del bucle de mensajes acaba en `shutdownApp()` = el cierre normal, que apaga el motor propio y corta el audio.
//
// Hilo: se instala una vez en el hilo principal al arrancar; el manejador corre en el hilo que lance la excepción. Nada
// de esto está en el hilo de audio ni se ejecuta salvo que el proceso ya esté muriendo.

#include <filesystem>
#include <functional>
#include <string>

namespace backlinedsp::ui
{
/// Instala el manejador y, en Windows, `WerSetFlags(WER_FAULT_REPORTING_NO_UI)` para que una caída no espere a un
/// diálogo de «Informe de errores de Windows» (la ventana del usuario ya no existe y el relanzamiento debe ser rápido).
/// Crea `logsDirectory` si no existe. Idempotente (la segunda llamada sólo cambia la carpeta). false si la carpeta no
/// se pudo crear (el manejador se instala igualmente y no escribirá nada). @thread main @blocking sí (crea una carpeta)
bool installUiCrashHandler(const std::filesystem::path& logsDirectory);

/// WER (Windows): `flags | WER_FAULT_REPORTING_NO_UI`. `getFlags` rellena los flags actuales (puede ser nula o fallar),
/// `setFlags` los aplica (nula = no existe en este sistema). Devuelve 0 si se aplicó; si no, el resultado de error, que
/// se anota en stderr y en `lastWerResult()`. Nunca lanza ni aborta: la interfaz arranca igual. Pura (sirve en todas
/// las plataformas; sólo Windows la enchufa a las funciones reales). @thread main
using WerGetFlagsFn = std::function<long(unsigned long*)>;
using WerSetFlagsFn = std::function<long(unsigned long)>;
long applyWerNoUi(const WerGetFlagsFn& getFlags, const WerSetFlagsFn& setFlags) noexcept;
/// Último resultado de `applyWerNoUi` (0 = bien o aún no se llamó).
long lastWerResult() noexcept;

/// `ui-crash-AAAAMMDD-HHMMSS.txt` para la hora local `timeText` ya formateada como `AAAAMMDD-HHMMSS`. Lógica pura.
std::string uiCrashFileName(const std::string& timeText);
} // namespace backlinedsp::ui
