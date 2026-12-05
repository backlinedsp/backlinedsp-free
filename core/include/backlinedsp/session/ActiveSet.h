#pragma once

// Comportamiento por encima de los límites de edición (WS-016): lo que pasa del límite existe, se ve en gris,
// no procesa y se guarda intacto. Funciones puras sobre el modelo de sesión.

#include "backlinedsp/Ids.h"
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/session/SessionModel.h"

#include <vector>

namespace backlinedsp
{
/// Qué procesa y qué no bajo unos límites. Canales: los EditionLimits::channels primeros en orden de sesión. Plugins:
/// recorriendo los canales activos en orden y cada cadena en orden, los EditionLimits::pluginInstances primeros que
/// no faltan (un plugin faltante no consume cupo). Plugins de canales inactivos o fuera de toda cadena: inactivos.
/// @thread main @owner valor @blocking no
struct ActiveSet
{
    std::vector<ChannelId> activeChannels;
    std::vector<ChannelId> inactiveChannels;
    std::vector<PluginId> activePlugins;
    std::vector<PluginId> inactivePlugins;
};

/// Calcula el ActiveSet. Pura. Implementa WS-016. @thread any @owner devuelve una copia @blocking no
ActiveSet resolveActiveSet(const SessionModel& session, const EditionLimits& limits);

/// Vista Rack para AudioGraph: canales inactivos con active = false y cadenas sólo con plugins activos. Pura.
/// Implementa WS-016. @thread any @owner devuelve una copia @blocking no
RackLayout toRackLayout(const SessionModel& session, const ActiveSet& active);

/// Uso frente a límites para `state.full.limits` y el indicador de Free. Pura. Implementa WS-016.
/// @thread any @owner valor @blocking no
EditionUsage computeUsage(const ActiveSet& active, const EditionLimits& limits, int remoteClientsInUse);
} // namespace backlinedsp
