#pragma once

// WS-198 (c1): la secuencia con la que una interfaz se despide del motor al salir. Separada de AppRoot para poder
// probarla con un motor real en proceso y sin ventana. Hilo: main de la interfaz; bloquea (hasta unos segundos) porque
// ocurre en el cierre. Nada de esto corre en el hilo de audio.
//
//  1. `bye` (lo manda `ProtocolRackSource::disconnect()`): el motor sabe que la interfaz se fue a propósito y no la
//  relanza.
//  2. Si el motor es propio (EngineOwnership): `engine.shutdown {save, onlyIfLastUi: true}` desde un cliente breve.
//     Con otra interfaz de escritorio conectada contesta `Kept` y sigue; un motor ajeno (`--headless`) no se toca.
//  3. Según `planExit`: esperar al hijo (y matarlo por su handle si no sale), esperar a que libere `engine.lock` (motor
//     adoptado: nunca se mata) o dejarlo.

#include "backlinedsp/ui/EngineOwnership.h"
#include "backlinedsp/ui/EngineProcess.h"

#include <chrono>

namespace backlinedsp::ui
{
class ProtocolRackSource;

struct ExitOptions
{
    bool save = true;                                                      ///< false = «Salir sin guardar»
    std::chrono::milliseconds waitChild = std::chrono::milliseconds(4000); ///< espera al hijo propio antes de matarlo
    std::chrono::milliseconds waitLock = std::chrono::milliseconds(4000);  ///< espera al lock de un motor adoptado
};

struct ExitReport
{
    EngineOwnership ownership = EngineOwnership::Foreign;
    bool shutdownRequested = false; ///< se envió `engine.shutdown` al menos una vez
    ShutdownReply reply = ShutdownReply::NoEngine;
    ExitPlan plan = ExitPlan::Leave;
    bool engineEnded = false; ///< el hijo terminó solo, o el lock quedó libre
    bool killedChild = false; ///< hubo que matar al hijo por su handle
};

/// Propiedad del motor al que está conectada la interfaz AHORA: lo lanzado por ella es propio; si no, manda el `role`
/// que publica `engine.json` (WS-198: un motor sin rol, anterior a esta tarea, es ajeno). @thread main @blocking sí
/// (lee un archivo)
EngineOwnership currentEngineOwnership(bool launchedByUs);

/// Despedida completa (ver arriba). Desconecta `source` (`bye`). Un motor propio contestó `Kept` -> `process` queda
/// abandonado (su destructor no lo mata). @thread main @blocking sí (hasta ~ waitChild o waitLock)
ExitReport closeEngineOnExit(ProtocolRackSource& source, EngineProcess& process, EngineOwnership ownership,
                             const ExitOptions& options = {});

/// WS-344: despedida de una interfaz que se reinicia (cambio de idioma) y deja la suya a otra: `bye` (el motor sabe que
/// no es una caída: sin pérdida ni relanzamiento) y NADA de `engine.shutdown`; un hijo propio se abandona (su
/// destructor no lo mata). El motor sigue y el audio no se corta. @thread main @blocking no
ExitReport closeEngineForRestart(ProtocolRackSource& source, EngineProcess& process);
} // namespace backlinedsp::ui
