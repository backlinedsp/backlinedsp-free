#pragma once

// Comandos `chain.exportRfx` y `chain.importRfx` (WS-038): leen o escriben el archivo y llaman a session/RfxChain.h.
// No es API pública: vive en core/src. Todo corre en main.

#include "backlinedsp/plugins/PluginScanner.h"
#include "engine/AudioHost.h"
#include "engine/SessionEditor.h"

namespace backlinedsp
{
/// Escribe la cadena del canal en `command.path`. No toca el modelo. @thread main @owner devuelve una copia
/// @blocking sí (E/S de disco)
EditOutcome runChainExportRfx(const SessionModel& session, const PluginCatalog* catalog, const ChainExportRfx& command);

/// WS-099: como runChainExportRfx, pero con `includeState` y audio real pide primero a los plugins del canal su estado
/// vivo (flushParamUpdates + captureStates, como al guardar) y lo deja en `session`. Sin `host` (o sin `includeState`)
/// equivale a runChainExportRfx. Un plugin que no entrega estado sale sin él y con aviso `plugin.noState` en
/// `warnings`.
/// @thread main @owner modifica el estado de los plugins del canal en `session` @blocking sí (plugins y disco)
EditOutcome runChainExportRfxLive(SessionModel& session, AudioHost* host, const PluginCatalog* catalog,
                                  const ChainExportRfx& command);

/// Lee `command.path` y añade sus plugins al canal. El motor marca la sesión como modificada si `ok()`.
/// @thread main @owner modifica `session` @blocking sí (E/S de disco)
EditOutcome runChainImportRfx(SessionModel& session, const PluginCatalog* catalog, const EditionLimits& limits,
                              const ChainImportRfx& command);
} // namespace backlinedsp
