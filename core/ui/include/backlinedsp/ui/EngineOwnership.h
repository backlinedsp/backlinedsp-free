#pragma once

// WS-198 (c1): ¿de quién es el motor al que está conectada la interfaz y qué hace ella al salir? Lógica pura, sin JUCE
// ni procesos (ADR-0003, enmienda de WS-198, preguntas 4 y 5). Hilo: main de la interfaz; nada de esto corre en el hilo
// de audio.
//
// La propiedad la decide el ROL que publica el motor en `engine.json`, no quién lo lanzó:
//  - lanzado por esta interfaz                    -> propio (OwnLaunched): lo cierra y, si no sale, lo mata por su
//  handle;
//  - adoptado y con rol "engine" (de la app)       -> propio (OwnAdopted): lo cierra, pero nunca lo mata;
//  - adoptado con rol "headless" o sin rol (motor anterior a WS-198) -> ajeno (Foreign): sólo se despide con `bye`.

#include <optional>
#include <string>

namespace backlinedsp::ui
{
enum class EngineOwnership
{
    OwnLaunched, ///< lo lanzó esta interfaz
    OwnAdopted,  ///< estaba en marcha y es el motor de la aplicación (rol "engine")
    Foreign      ///< independiente (`--headless`) o de una versión que no publica rol
};

/// Lo que contestó el motor a `engine.shutdown {save, onlyIfLastUi: true}`.
enum class ShutdownReply
{
    Stopped,  ///< ok: el motor se está cerrando
    Kept,     ///< ok con `data.kept = true`: queda otra interfaz de escritorio y el motor sigue
    NoEngine, ///< no hay `engine.json` o no se pudo conectar
    Failed    ///< el motor rechazó el comando o no contestó a tiempo
};

/// Qué hace la interfaz con el motor tras pedir el cierre.
enum class ExitPlan
{
    Leave,        ///< no tocarlo (ajeno, o sigue porque queda otra interfaz, o no se le puede ayudar)
    WaitThenKill, ///< esperar a que termine el proceso hijo; si no, matarlo por su handle
    WaitForLock   ///< esperar a que libere `engine.lock`; nunca matarlo (no es hijo nuestro)
};

/// `launchedByUs`: esta interfaz creó el proceso del motor. `publishedRole`: `role` de `engine.json` (vacío si el motor
/// es anterior a WS-198 o no hay archivo).
inline EngineOwnership decideOwnership(bool launchedByUs, const std::optional<std::string>& publishedRole)
{
    if (launchedByUs)
        return EngineOwnership::OwnLaunched;
    if (publishedRole && *publishedRole == "engine")
        return EngineOwnership::OwnAdopted;
    return EngineOwnership::Foreign;
}

/// ¿Hay que pedir `engine.shutdown` al salir? Un motor ajeno nunca se cierra desde la interfaz.
inline bool shouldRequestShutdown(EngineOwnership ownership)
{
    return ownership != EngineOwnership::Foreign;
}

/// Qué hacer tras la respuesta. Nunca se mata un motor que no se lanzó desde aquí ni uno que contestó `Kept`.
inline ExitPlan planExit(EngineOwnership ownership, ShutdownReply reply)
{
    switch (ownership)
    {
    case EngineOwnership::Foreign:
        return ExitPlan::Leave;
    case EngineOwnership::OwnLaunched:
        // Sin respuesta (o rechazado) el hijo propio se espera y, si no sale, se mata: es el comportamiento de siempre.
        return reply == ShutdownReply::Kept ? ExitPlan::Leave : ExitPlan::WaitThenKill;
    case EngineOwnership::OwnAdopted:
        return reply == ShutdownReply::Stopped ? ExitPlan::WaitForLock : ExitPlan::Leave;
    }
    return ExitPlan::Leave;
}
} // namespace backlinedsp::ui
